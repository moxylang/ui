#include "index.h"

#include <locale.h>
#include <math.h>
#include <string.h>

static int child_count(MxAxNode *node) { return node->children ? (int)node->children->len : 0; }

static int position(MxAxNode *node) {
  guint index = 0;
  if (node->parent && g_ptr_array_find(node->parent->children, node, &index)) return (int)index;
  return -1;
}

unsigned mx_ax_role(MxAxNode *node) {
  switch (node->role) {
    case MX_AX_APP: return ATSPI_ROLE_APPLICATION;
    case MX_AX_WINDOW: return ATSPI_ROLE_FRAME;
    case MX_ROLE_LABEL: return ATSPI_ROLE_LABEL;
    case MX_ROLE_BUTTON: return ATSPI_ROLE_PUSH_BUTTON;
    case MX_ROLE_CHECKBOX: return ATSPI_ROLE_CHECK_BOX;
    case MX_ROLE_SLIDER: return ATSPI_ROLE_SLIDER;
    case MX_ROLE_TEXT_FIELD: return ATSPI_ROLE_ENTRY;
    case MX_ROLE_TEXT_AREA: return ATSPI_ROLE_TEXT;
    case MX_ROLE_IMAGE: return ATSPI_ROLE_IMAGE;
    case MX_ROLE_DIALOG: return ATSPI_ROLE_DIALOG;
    default: return ATSPI_ROLE_UNKNOWN;
  }
}

static const char *role_name(MxAxNode *node) {
  switch (node->role) {
    case MX_AX_APP: return "application";
    case MX_AX_WINDOW: return "frame";
    case MX_ROLE_LABEL: return "label";
    case MX_ROLE_BUTTON: return "push button";
    case MX_ROLE_CHECKBOX: return "check box";
    case MX_ROLE_SLIDER: return "slider";
    case MX_ROLE_TEXT_FIELD: return "entry";
    case MX_ROLE_TEXT_AREA: return "text";
    case MX_ROLE_IMAGE: return "image";
    case MX_ROLE_DIALOG: return "dialog";
    default: return "unknown";
  }
}

const char *const *mx_ax_interfaces(MxAxNode *node) {
  static const char *const app[] = {MX_ATSPI "Accessible", MX_ATSPI "Application", NULL};
  static const char *const component[] = {MX_ATSPI "Accessible", MX_ATSPI "Component", NULL};
  static const char *const action[] = {MX_ATSPI "Accessible", MX_ATSPI "Component", MX_ATSPI "Action", NULL};
  static const char *const value[] = {MX_ATSPI "Accessible", MX_ATSPI "Component", MX_ATSPI "Value", NULL};
  static const char *const entry[] = {
    MX_ATSPI "Accessible", MX_ATSPI "Component", MX_ATSPI "Text", MX_ATSPI "EditableText", NULL,
  };
  switch (node->role) {
    case MX_AX_APP: return app;
    case MX_ROLE_BUTTON:
    case MX_ROLE_CHECKBOX: return action;
    case MX_ROLE_SLIDER: return value;
    case MX_ROLE_TEXT_FIELD:
    case MX_ROLE_TEXT_AREA: return entry;
    default: return component;
  }
}

void mx_ax_register(MxAxNode *node) {
  if (!mx_ax->bus || node->registrations[0]) return;
  const char *const *names = mx_ax_interfaces(node);
  g_main_context_push_thread_default(mx_ax->context);
  for (guint i = 0; names[i]; i++) {
    GDBusInterfaceInfo *info = g_dbus_node_info_lookup_interface(mx_ax->schema, names[i]);
    node->registrations[i] = g_dbus_connection_register_object(mx_ax->bus, node->path,
      info, &mx_ax_vtable, NULL, NULL, NULL);
  }
  g_main_context_pop_thread_default(mx_ax->context);
}

void mx_ax_unregister(MxAxNode *node) {
  if (!mx_ax->bus) return;
  for (guint i = 0; i < G_N_ELEMENTS(node->registrations); i++) {
    if (node->registrations[i]) {
      g_dbus_connection_unregister_object(mx_ax->bus, node->registrations[i]);
      node->registrations[i] = 0;
    }
  }
}

GVariant *mx_ax_ref(MxAxNode *node) {
  return g_variant_new("(so)", node && mx_ax->bus ? g_dbus_connection_get_unique_name(mx_ax->bus) : "",
    node ? node->path : MX_AX_NULL);
}

static GVariant *parent(MxAxNode *node) {
  if (node->parent) return mx_ax_ref(node->parent);
  if (mx_ax->desktop_bus) return g_variant_new("(so)", mx_ax->desktop_bus, mx_ax->desktop_path);
  return mx_ax_ref(NULL);
}

static GVariant *states(MxAxNode *node) {
  uint64_t bits = UINT64_C(1) << ATSPI_STATE_VISIBLE;
  if (mx_ax_showing(node)) bits |= UINT64_C(1) << ATSPI_STATE_SHOWING;
  if (!node->disabled) {
    bits |= UINT64_C(1) << ATSPI_STATE_ENABLED;
    bits |= UINT64_C(1) << ATSPI_STATE_SENSITIVE;
  }
  if (node->focusable) bits |= UINT64_C(1) << ATSPI_STATE_FOCUSABLE;
  if (node->role == MX_ROLE_DIALOG) bits |= UINT64_C(1) << ATSPI_STATE_MODAL;
  if (node->focused) {
    bits |= UINT64_C(1) << (node->role == MX_AX_WINDOW ? ATSPI_STATE_ACTIVE : ATSPI_STATE_FOCUSED);
  }
  if (node->role == MX_ROLE_CHECKBOX) {
    bits |= UINT64_C(1) << ATSPI_STATE_CHECKABLE;
    if (node->value[0] == '1') bits |= UINT64_C(1) << ATSPI_STATE_CHECKED;
  }
  if (mx_editable_text(node->role)) {
    if (!node->disabled) bits |= UINT64_C(1) << ATSPI_STATE_EDITABLE;
    bits |= UINT64_C(1) << (node->role == MX_ROLE_TEXT_AREA ? ATSPI_STATE_MULTI_LINE : ATSPI_STATE_SINGLE_LINE);
    bits |= UINT64_C(1) << ATSPI_STATE_SELECTABLE_TEXT;
  }
  uint32_t words[] = {(uint32_t)bits, (uint32_t)(bits >> 32)};
  return g_variant_new_fixed_array(G_VARIANT_TYPE_UINT32, words, G_N_ELEMENTS(words), sizeof(words[0]));
}

static const char *description(MxAxNode *node) { return node->role == MX_ROLE_DIALOG ? node->value : ""; }

GVariant *mx_ax_cache_item(MxAxNode *node) {
  return g_variant_new("(@(so)@(so)@(so)ii@assus@au)", mx_ax_ref(node), mx_ax_ref(mx_ax->root),
    parent(node), position(node), child_count(node), g_variant_new_strv(mx_ax_interfaces(node), -1),
    node->name, mx_ax_role(node), description(node), states(node));
}

static void append_cache(GVariantBuilder *items, MxAxNode *node) {
  g_variant_builder_add_value(items, mx_ax_cache_item(node));
  for (int i = 0; i < child_count(node); i++) append_cache(items, g_ptr_array_index(node->children, i));
}

bool mx_ax_action(MxAxNode *node, int command, const char *text, long start, long end) {
  if (node->disabled || !node->parent || node->role == MX_AX_WINDOW) return false;
  MxWindow *window = mx_find_window(node->token);
  return window && window->access && window->access(node->token, node->id, command, text, start, end);
}

static const char *locale(void) {
  const char *language = setlocale(LC_CTYPE, NULL);
  return language ? language : "C";
}

static GVariant *accessible(MxAxNode *node, const char *method, GVariant *args) {
  if (g_str_equal(method, "GetChildren")) {
    GVariantBuilder list;
    g_variant_builder_init(&list, G_VARIANT_TYPE("a(so)"));
    for (int i = 0; i < child_count(node); i++)
      g_variant_builder_add_value(&list, mx_ax_ref(g_ptr_array_index(node->children, i)));
    return g_variant_new("(a(so))", &list);
  }
  if (g_str_equal(method, "GetChildAtIndex")) {
    gint index;
    g_variant_get(args, "(i)", &index);
    MxAxNode *child = index >= 0 && index < child_count(node) ? g_ptr_array_index(node->children, index) : NULL;
    return g_variant_new("(@(so))", mx_ax_ref(child));
  }
  if (g_str_equal(method, "GetIndexInParent")) return g_variant_new("(i)", position(node));
  if (g_str_equal(method, "GetRole")) return g_variant_new("(u)", mx_ax_role(node));
  if (g_str_equal(method, "GetRoleName") || g_str_equal(method, "GetLocalizedRoleName"))
    return g_variant_new("(s)", role_name(node));
  if (g_str_equal(method, "GetState")) return g_variant_new("(@au)", states(node));
  if (g_str_equal(method, "GetApplication")) return g_variant_new("(@(so))", mx_ax_ref(mx_ax->root));
  if (g_str_equal(method, "GetInterfaces")) return g_variant_new("(^as)", mx_ax_interfaces(node));
  if (g_str_equal(method, "GetRelationSet"))
    return g_variant_new("(@a(ua(so)))", g_variant_new_array(G_VARIANT_TYPE("(ua(so))"), NULL, 0));
  if (g_str_equal(method, "GetAttributes")) {
    GVariantBuilder attributes;
    g_variant_builder_init(&attributes, G_VARIANT_TYPE("a{ss}"));
    g_variant_builder_add(&attributes, "{ss}", "toolkit", "Moxy UI");
    return g_variant_new("(a{ss})", &attributes);
  }
  return NULL;
}

static GVariant *action(MxAxNode *node, const char *method, GVariant *args) {
  const char *name = node->role == MX_ROLE_CHECKBOX ? "toggle" : "click";
  if (g_str_equal(method, "GetActions")) {
    GVariantBuilder list;
    g_variant_builder_init(&list, G_VARIANT_TYPE("a(sss)"));
    g_variant_builder_add(&list, "(sss)", name, "", "");
    return g_variant_new("(a(sss))", &list);
  }
  int index;
  g_variant_get(args, "(i)", &index);
  if (g_str_equal(method, "DoAction"))
    return g_variant_new("(b)", index == 0 && mx_ax_action(node, MX_AX_PRESS, NULL, 0, 0));
  if (g_str_equal(method, "GetName") || g_str_equal(method, "GetLocalizedName"))
    return g_variant_new("(s)", index == 0 ? name : "");
  if (g_str_equal(method, "GetDescription") || g_str_equal(method, "GetKeyBinding"))
    return g_variant_new("(s)", "");
  return NULL;
}

static GVariant *read_property(GDBusConnection *bus, const char *sender, const char *path,
                              const char *interface, const char *property, GError **error, gpointer data) {
  (void)bus; (void)sender; (void)data;
  MxAxNode *node = g_hash_table_lookup(mx_ax->paths, path);
  if (g_str_equal(property, "version")) return g_variant_new_uint32(1);
  if (!node) goto unknown;

  if (g_str_equal(interface, MX_ATSPI "Accessible")) {
    if (g_str_equal(property, "Name")) return g_variant_new_string(node->name);
    if (g_str_equal(property, "Parent")) return parent(node);
    if (g_str_equal(property, "ChildCount")) return g_variant_new_int32(child_count(node));
    if (g_str_equal(property, "AccessibleId")) return g_variant_new_string(node->id);
    if (g_str_equal(property, "Locale")) return g_variant_new_string(locale());
    if (g_str_equal(property, "Description")) return g_variant_new_string(description(node));
    if (g_str_equal(property, "HelpText")) return g_variant_new_string("");
  } else if (g_str_equal(interface, MX_ATSPI "Application")) {
    if (g_str_equal(property, "ToolkitName")) return g_variant_new_string("Moxy UI");
    if (g_str_equal(property, "Version") || g_str_equal(property, "ToolkitVersion")) return g_variant_new_string("0.1.0");
    if (g_str_equal(property, "AtspiVersion")) return g_variant_new_string("2.1");
    if (g_str_equal(property, "InterfaceVersion")) return g_variant_new_uint32(1);
    if (g_str_equal(property, "Id")) return g_variant_new_int32(mx_ax->app_id);
  } else if (g_str_equal(interface, MX_ATSPI "Action") && g_str_equal(property, "NActions")) {
    return g_variant_new_int32(1);
  } else if (g_str_equal(interface, MX_ATSPI "Value")) {
    if (g_str_equal(property, "MinimumValue")) return g_variant_new_double(0);
    if (g_str_equal(property, "MaximumValue")) return g_variant_new_double(1);
    if (g_str_equal(property, "MinimumIncrement")) return g_variant_new_double(0.05);
    if (g_str_equal(property, "CurrentValue")) return g_variant_new_double(g_ascii_strtod(node->value, NULL));
    if (g_str_equal(property, "Text")) return g_variant_new_string(node->value);
  } else if (g_str_equal(interface, MX_ATSPI "Text")) {
    if (g_str_equal(property, "CharacterCount")) return g_variant_new_int32(mx_ax_count(node->value));
    if (g_str_equal(property, "CaretOffset")) return g_variant_new_int32(mx_ax_char_at_byte(node->value, node->caret));
  }
unknown:
  g_set_error_literal(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY, "Unknown accessibility property");
  return NULL;
}

static gboolean write_property(GDBusConnection *bus, const char *sender, const char *path,
                                const char *interface, const char *property, GVariant *value,
                                GError **error, gpointer data) {
  (void)bus; (void)sender; (void)data;
  MxAxNode *node = g_hash_table_lookup(mx_ax->paths, path);
  if (node == mx_ax->root && g_str_equal(interface, MX_ATSPI "Application") && g_str_equal(property, "Id")) {
    mx_ax->app_id = g_variant_get_int32(value);
    return TRUE;
  }
  if (node && node->role == MX_ROLE_SLIDER && g_str_equal(interface, MX_ATSPI "Value") &&
      g_str_equal(property, "CurrentValue")) {
    double number = g_variant_get_double(value);
    if (isfinite(number) && number >= 0 && number <= 1) {
      char text[G_ASCII_DTOSTR_BUF_SIZE];
      g_ascii_dtostr(text, sizeof(text), number);
      if (mx_ax_action(node, MX_AX_SET_VALUE, text, 0, 0)) return TRUE;
    }
  }
  g_set_error_literal(error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS, "Accessibility value rejected");
  return FALSE;
}

static GVariant *call(MxAxNode *node, const char *path, const char *interface,
                       const char *method, GVariant *args) {
  if (g_str_equal(path, MX_AX_CACHE) && g_str_equal(method, "GetItems")) {
    GVariantBuilder list;
    g_variant_builder_init(&list, G_VARIANT_TYPE("a" MX_AX_ITEM));
    if (mx_ax->root) append_cache(&list, mx_ax->root);
    return g_variant_new("(a" MX_AX_ITEM ")", &list);
  }
  if (!node) return NULL;
  if (g_str_equal(interface, MX_ATSPI "Accessible")) return accessible(node, method, args);
  if (g_str_equal(interface, MX_ATSPI "Action")) return action(node, method, args);
  if (g_str_equal(interface, MX_ATSPI "Component")) return mx_ax_component(node, method, args);
  if (g_str_equal(interface, MX_ATSPI "Text")) return mx_ax_text(node, method, args);
  if (g_str_equal(interface, MX_ATSPI "EditableText")) return mx_ax_edit(node, method, args);
  if (g_str_equal(interface, MX_ATSPI "Application")) {
    if (g_str_equal(method, "GetLocale")) return g_variant_new("(s)", locale());
    if (g_str_equal(method, "GetApplicationBusAddress")) return g_variant_new("(s)", "");
  }
  return NULL;
}

static void method_call(GDBusConnection *bus, const char *sender, const char *path,
                         const char *interface, const char *method, GVariant *args,
                         GDBusMethodInvocation *invocation, gpointer data) {
  (void)bus; (void)sender; (void)data;
  GVariant *reply = call(g_hash_table_lookup(mx_ax->paths, path), path, interface, method, args);
  if (reply) g_dbus_method_invocation_return_value(invocation, reply);
  else g_dbus_method_invocation_return_error_literal(invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
    "Unsupported accessibility operation");
}

const GDBusInterfaceVTable mx_ax_vtable = {
  .method_call = method_call, .get_property = read_property, .set_property = write_property,
};
