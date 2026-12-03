#include "index.h"

#include <string.h>

static MxAxNode *make_node(MxAxNode *parent, int role, int token, const char *id, char *path) {
  MxAxNode *node = g_new0(MxAxNode, 1);
  *node = (MxAxNode){
    .parent = parent, .role = role, .token = token, .id = g_strdup(id),
    .path = path, .name = g_strdup(""), .value = g_strdup(""), .shown = true,
  };
  if (role == MX_AX_APP || role == MX_AX_WINDOW || role == MX_ROLE_DIALOG)
    node->children = g_ptr_array_new();
  if (role == MX_AX_WINDOW || role == MX_ROLE_DIALOG) node->next = g_ptr_array_new();
  if (role == MX_AX_WINDOW) node->ids = g_hash_table_new(g_str_hash, g_str_equal);
  g_hash_table_insert(mx_ax->paths, node->path, node);
  return node;
}

static void free_node(MxAxNode *node) {
  if (node->children) {
    for (guint i = 0; i < node->children->len; i++) free_node(g_ptr_array_index(node->children, i));
    g_ptr_array_unref(node->children);
  }
  if (node->ids) g_hash_table_unref(node->ids);
  if (node->next) g_ptr_array_unref(node->next);
  g_clear_pointer(&node->text_cells, g_array_unref);
  mx_ax_unregister(node);
  g_hash_table_remove(mx_ax->paths, node->path);
  g_free(node->id);
  g_free(node->path);
  g_free(node->name);
  g_free(node->value);
  g_free(node);
}

void mx_ax_tree_free(void) {
  if (mx_ax->root) free_node(mx_ax->root);
  mx_ax->root = NULL;
}

static void announce_node(MxAxNode *node) {
  if (!mx_ax->bus) return;
  mx_ax_signal(MX_AX_CACHE, MX_ATSPI "Cache", "AddAccessible",
    g_variant_new("(@" MX_AX_ITEM ")", mx_ax_cache_item(node)));
}

static void remove_node(MxAxNode *node) {
  if (node->children) {
    for (guint i = 0; i < node->children->len; i++) remove_node(g_ptr_array_index(node->children, i));
  }
  if (!mx_ax->bus) return;
  mx_ax_event(node, MX_ATSPI "Event.Object", "StateChanged", "defunct", 1, 0, NULL);
  mx_ax_signal(MX_AX_CACHE, MX_ATSPI "Cache", "RemoveAccessible",
    g_variant_new("(@(so))", mx_ax_ref(node)));
}

static void children_changed(MxAxNode *parent, MxAxNode *child, int index, bool added) {
  mx_ax_event(parent, MX_ATSPI "Event.Object", "ChildrenChanged", added ? "add" : "remove",
    index, 0, mx_ax_ref(child));
}

void mx_ax_add_window(MxWindow *window) {
  if (!mx_ax) return;
  const char *title = window->title;
  if (!mx_ax->root) {
    MxAxNode *root = make_node(NULL, MX_AX_APP, 0, "application", g_strdup(MX_AX_ROOT));
    g_free(root->name);
    root->name = g_utf8_make_valid(title ? title : "Moxy UI", -1);
    mx_ax->root = root;
    mx_ax_register(root);
  }

  int token = window->token;
  MxAxNode *node = make_node(mx_ax->root, MX_AX_WINDOW, token, "window",
    g_strdup_printf(MX_AX_ROOT "/window%d", token));
  node->shown = window->visible;
  g_free(node->name);
  node->name = g_utf8_make_valid(title ? title : "", -1);
  g_hash_table_insert(mx_ax->windows, GINT_TO_POINTER(token), node);
  g_ptr_array_add(mx_ax->root->children, node);
  mx_ax_register(node);
  announce_node(node);
  children_changed(mx_ax->root, node, mx_ax->root->children->len - 1, true);
  mx_ax_event(node, MX_ATSPI "Event.Window", "Create", "", 0, 0, NULL);
}

void mx_ax_remove_window(int token) {
  if (!mx_ax) return;
  MxAxNode *node = g_hash_table_lookup(mx_ax->windows, GINT_TO_POINTER(token));
  if (!node) return;
  guint index = 0;
  if (g_ptr_array_find(mx_ax->root->children, node, &index)) {
    g_ptr_array_remove_index(mx_ax->root->children, index);
    children_changed(mx_ax->root, node, index, false);
  }
  mx_ax_event(node, MX_ATSPI "Event.Window", "Destroy", "", 0, 0, NULL);
  g_hash_table_remove(mx_ax->windows, GINT_TO_POINTER(token));
  remove_node(node);
  free_node(node);
}

void mx_ax_window_state(int token, bool focused, bool shown) {
  if (!mx_ax) return;
  MxAxNode *node = g_hash_table_lookup(mx_ax->windows, GINT_TO_POINTER(token));
  if (!node) return;
  if (node->shown != shown) {
    node->shown = shown;
    mx_ax_event(node, MX_ATSPI "Event.Object", "StateChanged", "showing", shown, 0, NULL);
  }
  if (node->focused != focused) {
    node->focused = focused;
    mx_ax_event(node, MX_ATSPI "Event.Object", "StateChanged", "active", focused, 0, NULL);
    mx_ax_event(node, MX_ATSPI "Event.Window", focused ? "Activate" : "Deactivate", "", 0, 0, NULL);
  }
}

static MxAxNode *window_node(int token) {
  return mx_ax ? g_hash_table_lookup(mx_ax->windows, GINT_TO_POINTER(token)) : NULL;
}

static void set_node_name(MxAxNode *node, const char *name, bool notify) {
  if (g_str_equal(node->name, name)) return;
  g_free(node->name);
  node->name = g_utf8_make_valid(name, -1);
  if (notify) mx_ax_event(node, MX_ATSPI "Event.Object", "PropertyChange", "accessible-name",
    0, 0, g_variant_new_string(node->name));
}

void mx_ax_window_title(int token, const char *title) {
  MxAxNode *node = window_node(token);
  if (node) set_node_name(node, title, true);
}

static void begin_children(MxAxNode *node) {
  node->seen = false;
  if (!node->next) return;
  g_ptr_array_set_size(node->next, 0);
  for (guint i = 0; i < node->children->len; i++)
    begin_children(g_ptr_array_index(node->children, i));
}

void mxp_access_begin(int token) {
  MxAxNode *window = window_node(token);
  if (!window) return;
  g_clear_pointer(&window->text_cells, g_array_unref);
  begin_children(window);
}

int mxp_access_text_geometry(int token) { return window_node(token) != NULL; }

void mxp_access_text_line(int token, long start, long end, long next, float x, float y, float height,
    float cx, float cy, float cw, float ch, int upstream, const char *text, void *shape) {
  (void)next; (void)upstream;
  MxAxNode *window = window_node(token);
  if (window) mx_ax_collect_line(&window->text_cells, start, end, x, y, height,
    cx, cy, cw, ch, text, shape);
}

static void text_changed(MxAxNode *node, const char *old, const char *value) {
  const char *left = old, *right = value;
  while (*left && *right) {
    const char *a = g_utf8_next_char(left), *b = g_utf8_next_char(right);
    if (a - left != b - right || memcmp(left, right, a - left)) break;
    left = a;
    right = b;
  }
  const char *end_old = old + strlen(old), *end_new = value + strlen(value);
  while (end_old > left && end_new > right) {
    const char *a = g_utf8_find_prev_char(left, end_old);
    const char *b = g_utf8_find_prev_char(right, end_new);
    if (!a || !b || end_old - a != end_new - b || memcmp(a, b, end_old - a)) break;
    end_old = a;
    end_new = b;
  }
  int position = g_utf8_pointer_to_offset(old, left);
  if (end_old > left) {
    mx_ax_event(node, MX_ATSPI "Event.Object", "TextChanged", "delete", position,
      g_utf8_strlen(left, end_old - left), g_variant_new_take_string(g_strndup(left, end_old - left)));
  }
  if (end_new > right) {
    mx_ax_event(node, MX_ATSPI "Event.Object", "TextChanged", "insert", position,
      g_utf8_strlen(right, end_new - right), g_variant_new_take_string(g_strndup(right, end_new - right)));
  }
}

static void changed_value(MxAxNode *node, char *old) {
  if (node->role == MX_ROLE_CHECKBOX) {
    mx_ax_event(node, MX_ATSPI "Event.Object", "StateChanged", "checked", node->value[0] == '1', 0, NULL);
  } else if (node->role == MX_ROLE_SLIDER) {
    mx_ax_event(node, MX_ATSPI "Event.Object", "PropertyChange", "accessible-value", 0, 0,
      g_variant_new_double(g_ascii_strtod(node->value, NULL)));
  } else if (mx_editable_text(node->role)) {
    text_changed(node, old, node->value);
  } else if (node->role == MX_ROLE_DIALOG) {
    mx_ax_event(node, MX_ATSPI "Event.Object", "PropertyChange", "accessible-description", 0, 0,
      g_variant_new_string(node->value));
  }
}

void mxp_access_add(int token, const char *id, const char *parent_id, int role, const char *label,
  const char *value, float x, float y, float w, float h, int focused, int focusable,
  int disabled, long anchor, long caret) {
  MxAxNode *window = window_node(token);
  if (!window) return;
  g_autoptr(GArray) cells = g_steal_pointer(&window->text_cells);
  if (!id || !*id) return;
  MxAxNode *parent = parent_id ? g_hash_table_lookup(window->ids, parent_id) : window;
  if (!parent || (parent != window && (!parent->seen || parent->role != MX_ROLE_DIALOG))) return;
  MxAxNode *node = g_hash_table_lookup(window->ids, id);
  if (node && node->seen) return;
  // a new parent gives this id a new AT-SPI object path
  if (node && node->parent != parent) node = NULL;
  bool created = !node;
  if (!node) {
    node = make_node(parent, role, token, id, g_strdup_printf("%s/node%u",
      window->path, ++mx_ax->next_id));
    g_hash_table_replace(window->ids, node->id, node);
  } else if (node->role != role) {
    mx_ax_unregister(node);
    node->role = role;
    if (role == MX_ROLE_DIALOG && !node->next) {
      node->children = g_ptr_array_new();
      node->next = g_ptr_array_new();
    }
    mx_ax_register(node);
    mx_ax_event(node, MX_ATSPI "Event.Object", "PropertyChange", "accessible-role", 0, 0, g_variant_new_uint32(mx_ax_role(node)));
  }
  const char *name = label ? label : "";
  const char *content = value ? value : "";
  g_clear_pointer(&node->text_cells, g_array_unref);
  if (mx_editable_text(role)) node->text_cells = g_steal_pointer(&cells);
  set_node_name(node, name, !created);
  if (!g_str_equal(node->value, content)) {
    char *old = node->value;
    node->value = g_utf8_make_valid(content, -1);
    if (!created) changed_value(node, old);
    g_free(old);
  }
  node->rect[0] = x;
  node->rect[1] = y;
  node->rect[2] = w;
  node->rect[3] = h;
  bool shown = w > 0 && h > 0;
  if (!created && node->shown != shown)
    mx_ax_event(node, MX_ATSPI "Event.Object", "StateChanged", "showing", shown, 0, NULL);
  node->shown = shown;
  if (!created && node->disabled != (disabled != 0)) {
    mx_ax_event(node, MX_ATSPI "Event.Object", "StateChanged", "enabled", !disabled, 0, NULL);
    mx_ax_event(node, MX_ATSPI "Event.Object", "StateChanged", "sensitive", !disabled, 0, NULL);
  }
  if (!created && node->focusable != (focusable != 0)) {
    mx_ax_event(node, MX_ATSPI "Event.Object", "StateChanged", "focusable", focusable, 0, NULL);
  }
  if (!created && node->focused != (focused != 0)) {
    mx_ax_event(node, MX_ATSPI "Event.Object", "StateChanged", "focused", focused, 0, NULL);
  }
  if (!created && node->caret != caret) {
    mx_ax_event(node, MX_ATSPI "Event.Object", "TextCaretMoved", "", mx_ax_char_at_byte(node->value, caret), 0, NULL);
  }
  if (!created && (node->anchor != anchor || node->caret != caret) &&
      (node->anchor != node->caret || anchor != caret)) {
    mx_ax_event(node, MX_ATSPI "Event.Object", "TextSelectionChanged", "", 0, 0, NULL);
  }
  node->anchor = anchor;
  node->caret = caret;
  node->disabled = disabled;
  node->focusable = focusable;
  node->focused = focused;
  node->seen = true;
  g_ptr_array_add(parent->next, node);
}

static void swap_children(MxAxNode *node) {
  if (!node->next) return;
  GPtrArray *previous = node->children;
  node->children = node->next;
  node->next = previous;
  for (guint i = 0; i < node->children->len; i++)
    swap_children(g_ptr_array_index(node->children, i));
}

static void forget_ids(MxAxNode *window, MxAxNode *node) {
  if (g_hash_table_lookup(window->ids, node->id) == node) g_hash_table_remove(window->ids, node->id);
  for (guint i = 0; node->children && i < node->children->len; i++)
    forget_ids(window, g_ptr_array_index(node->children, i));
}

static void publish_children(MxAxNode *window, MxAxNode *parent) {
  if (!parent->next) return;
  GPtrArray *previous = parent->next;
  GPtrArray *current = parent->children;
  guint prefix = 0;
  while (prefix < previous->len && prefix < current->len &&
      g_ptr_array_index(previous, prefix) == g_ptr_array_index(current, prefix)) prefix++;

  for (guint i = previous->len; i > prefix; i--) {
    MxAxNode *node = g_ptr_array_index(previous, i - 1);
    children_changed(parent, node, i - 1, false);
    if (!node->seen) {
      forget_ids(window, node);
      remove_node(node);
      free_node(node);
    }
  }
  for (guint i = 0; i < current->len; i++) {
    MxAxNode *node = g_ptr_array_index(current, i);
    if (!node->registrations[0]) {
      mx_ax_register(node);
      announce_node(node);
    }
    if (i >= prefix) children_changed(parent, node, i, true);
    publish_children(window, node);
  }
}

void mxp_access_end(int token) {
  MxAxNode *window = window_node(token);
  if (!window) return;
  swap_children(window);
  publish_children(window, window);
}

static void register_children(MxAxNode *node) {
  mx_ax_register(node);
  for (guint i = 0; node->children && i < node->children->len; i++)
    register_children(g_ptr_array_index(node->children, i));
}

void mx_ax_register_all(void) { if (mx_ax->root) register_children(mx_ax->root); }
