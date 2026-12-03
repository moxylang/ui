#include "window.h"

#include <gio/gio.h>
#include <string.h>

static const char desktop[] = "org.freedesktop.portal.Desktop";
static const char root[] = "/org/freedesktop/portal/desktop";
static const char chooser[] = "org.freedesktop.portal.FileChooser";
static const char request_type[] = "org.freedesktop.portal.Request";

typedef struct {
  GDBusConnection *bus;
  int id, window, flags;
  char *title, *directory, *name, *handle;
  MxPathResult result;
  guint response, owner;
  bool opening, cancelled;
} Prompt;

static GHashTable *prompts;
static GDBusConnection *portal_bus;
static unsigned pending_calls;

static Prompt *find(int id) {
  return prompts ? g_hash_table_lookup(prompts, GINT_TO_POINTER(id)) : NULL;
}

static void dispose(Prompt *prompt) {
  if (prompt->response) g_dbus_connection_signal_unsubscribe(prompt->bus, prompt->response);
  if (prompt->owner) g_dbus_connection_signal_unsubscribe(prompt->bus, prompt->owner);
  g_clear_object(&prompt->bus);
  g_free(prompt->title);
  g_free(prompt->directory);
  g_free(prompt->name);
  g_free(prompt->handle);
  g_free(prompt);
}

static void finish(Prompt *prompt, int status, const char *error, GPtrArray *paths) {
  int id = prompt->id;
  MxPathResult result = prompt->cancelled ? NULL : prompt->result;
  g_hash_table_remove(prompts, GINT_TO_POINTER(id));
  dispose(prompt);
  if (!result) return;
  for (guint i = 0; paths && i < paths->len; i++) result(id, MX_PATH_ITEM, paths->pdata[i]);
  result(id, status, error);
}

static void close_portal(Prompt *prompt) {
  if (!prompt->handle) return;
  g_dbus_connection_call(prompt->bus, desktop, prompt->handle, request_type, "Close",
    NULL, NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
}

static void response(GDBusConnection *bus, const char *sender, const char *object,
    const char *interface, const char *signal, GVariant *message, void *data) {
  (void)bus; (void)sender; (void)interface; (void)signal;
  Prompt *prompt = find(GPOINTER_TO_INT(data));
  if (!prompt || g_strcmp0(object, prompt->handle) ||
      !g_variant_is_of_type(message, G_VARIANT_TYPE("(ua{sv})"))) return;
  guint code = 0;
  GVariant *results = NULL;
  g_variant_get(message, "(u@a{sv})", &code, &results);
  GVariant *uris = g_variant_lookup_value(results, "uris", G_VARIANT_TYPE_STRING_ARRAY);
  GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
  bool valid = code == 0 && uris != NULL;
  if (valid) {
    GVariantIter iterator;
    const char *uri;
    g_variant_iter_init(&iterator, uris);
    while (g_variant_iter_next(&iterator, "&s", &uri)) {
      char *host = NULL;
      char *path = g_filename_from_uri(uri, &host, NULL);
      if (!path || (host && g_ascii_strcasecmp(host, "localhost") != 0)) valid = false;
      g_free(host);
      if (!valid) { g_free(path); break; }
      g_ptr_array_add(paths, path);
    }
    valid = valid && paths->len && ((prompt->flags & MX_PATH_MULTIPLE) || paths->len == 1);
  }
  if (uris) g_variant_unref(uris);
  g_variant_unref(results);
  if (valid) finish(prompt, MX_PATH_SELECTED, NULL, paths);
  else if (code == 1) finish(prompt, MX_PATH_CANCELLED, NULL, NULL);
  else finish(prompt, MX_PATH_ERROR, "The desktop portal could not return a file selection.", NULL);
  g_ptr_array_unref(paths);
}

static void owner_changed(GDBusConnection *bus, const char *sender, const char *object,
    const char *interface, const char *signal, GVariant *message, void *data) {
  (void)bus; (void)sender; (void)object; (void)interface; (void)signal;
  const char *name, *previous, *next;
  g_variant_get(message, "(&s&s&s)", &name, &previous, &next);
  (void)name;
  Prompt *prompt = find(GPOINTER_TO_INT(data));
  if (prompt && *previous && strcmp(previous, next))
    finish(prompt, MX_PATH_ERROR, "The desktop file picker disconnected.", NULL);
}

static void opened(GObject *object, GAsyncResult *completion, void *data) {
  pending_calls--;
  GError *error = NULL;
  GVariant *answer = g_dbus_connection_call_finish(G_DBUS_CONNECTION(object), completion, &error);
  Prompt *prompt = find(GPOINTER_TO_INT(data));
  if (prompt) {
    prompt->opening = false;
    if (!answer) finish(prompt, MX_PATH_ERROR, error ? error->message : NULL, NULL);
    else {
      const char *handle;
      g_variant_get(answer, "(&o)", &handle);
      g_free(prompt->handle);
      prompt->handle = g_strdup(handle);
      if (prompt->cancelled) {
        close_portal(prompt);
        finish(prompt, MX_PATH_CANCELLED, NULL, NULL);
      }
    }
  }
  if (answer) g_variant_unref(answer);
  g_clear_error(&error);
}

static void open_portal(Prompt *prompt, const char *parent) {
  GError *error = NULL;
  if (portal_bus && g_dbus_connection_is_closed(portal_bus)) g_clear_object(&portal_bus);
  if (!portal_bus) portal_bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
  if (!portal_bus) {
    finish(prompt, MX_PATH_ERROR,
      error ? error->message : "No desktop session bus is available.", NULL);
    g_clear_error(&error);
    return;
  }
  prompt->bus = g_object_ref(portal_bus);
  const char *unique = g_dbus_connection_get_unique_name(prompt->bus);
  char *client = g_strdup(unique + 1);
  g_strdelimit(client, ".", '_');
  char *token = g_strdup_printf("moxy%d", prompt->id);
  prompt->handle = g_strdup_printf("%s/request/%s/%s", root, client, token);
  g_free(client);

  GVariantBuilder options;
  g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
  g_variant_builder_add(&options, "{sv}", "handle_token", g_variant_new_string(token));
  g_variant_builder_add(&options, "{sv}", "modal", g_variant_new_boolean(TRUE));
  bool save = (prompt->flags & MX_PATH_SAVE) != 0;
  if (!save) {
    g_variant_builder_add(&options, "{sv}", "multiple",
      g_variant_new_boolean((prompt->flags & MX_PATH_MULTIPLE) != 0));
    g_variant_builder_add(&options, "{sv}", "directory",
      g_variant_new_boolean((prompt->flags & MX_PATH_DIRECTORIES) != 0));
  }
  if (prompt->directory && *prompt->directory)
    g_variant_builder_add(&options, "{sv}", "current_folder",
      g_variant_new_bytestring(prompt->directory));
  if (save && prompt->name && *prompt->name)
    g_variant_builder_add(&options, "{sv}", "current_name", g_variant_new_string(prompt->name));
  g_free(token);

  GMainContext *context = g_main_context_default();
  g_main_context_push_thread_default(context);
  void *id = GINT_TO_POINTER(prompt->id);
  prompt->response = g_dbus_connection_signal_subscribe(prompt->bus, desktop, request_type,
    "Response", NULL, NULL, G_DBUS_SIGNAL_FLAGS_NONE, response, id, NULL);
  prompt->owner = g_dbus_connection_signal_subscribe(prompt->bus, "org.freedesktop.DBus",
    "org.freedesktop.DBus", "NameOwnerChanged", "/org/freedesktop/DBus", desktop,
    G_DBUS_SIGNAL_FLAGS_NONE, owner_changed, id, NULL);
  prompt->opening = true;
  pending_calls++;
  g_dbus_connection_call(prompt->bus, desktop, root, chooser, save ? "SaveFile" : "OpenFile",
    g_variant_new("(ssa{sv})", parent, prompt->title, &options), G_VARIANT_TYPE("(o)"),
    G_DBUS_CALL_FLAGS_NONE, -1, NULL, opened, id);
  g_main_context_pop_thread_default(context);
}

void mx_prompt_ready(int id, const char *parent) {
  Prompt *prompt = find(id);
  if (prompt && !prompt->bus) open_portal(prompt, parent);
}

static void start(int id) {
  Prompt *prompt = find(id);
  if (!prompt) return;
  MxWindow *window = mx_find_window(prompt->window);
  if (window) mx_prompt_parent(window, id);
  else finish(prompt, MX_PATH_CANCELLED, NULL, NULL);
}

int mxp_prompt_mixed_paths(void) { return 0; }

int mxp_prompt_paths(int token, int id, int flags, const char *title,
    const char *directory, const char *name, MxPathResult result) {
  MxWindow *window = mx_find_window(token);
  if (!window || !result || find(id)) return 0;
  if ((flags & (MX_PATH_FILES | MX_PATH_DIRECTORIES)) == (MX_PATH_FILES | MX_PATH_DIRECTORIES))
    return 0;
  bool save = (flags & MX_PATH_SAVE) != 0;
  Prompt *prompt = g_new0(Prompt, 1);
  *prompt = (Prompt){.id = id, .window = token, .flags = flags, .result = result,
    .title = g_utf8_make_valid(title && *title ? title : save ? "Save File" : "Open File", -1),
    .directory = g_strdup(directory), .name = name ? g_utf8_make_valid(name, -1) : NULL};
  if (!prompts) prompts = g_hash_table_new(g_direct_hash, g_direct_equal);
  g_hash_table_insert(prompts, GINT_TO_POINTER(id), prompt);
  mxp_after(id, 0, start);
  return 1;
}

void mxp_cancel_path_prompt(int id) {
  Prompt *prompt = find(id);
  if (!prompt) return;
  prompt->cancelled = true;
  close_portal(prompt);
  if (!prompt->opening) finish(prompt, MX_PATH_CANCELLED, NULL, NULL);
}

bool mx_prompt_pending(void) {
  return (prompts && g_hash_table_size(prompts) != 0) || pending_calls != 0;
}

void mx_prompt_shutdown(void) {
  if (!prompts) return;
  GList *ids = g_hash_table_get_keys(prompts);
  for (GList *id = ids; id; id = id->next) mxp_cancel_path_prompt(GPOINTER_TO_INT(id->data));
  g_list_free(ids);
  for (unsigned i = 0; i < 32 && g_main_context_iteration(NULL, FALSE); i++);
  // send queued Close calls before the last window takes down the event loop
  if (portal_bus) g_dbus_connection_flush_sync(portal_bus, NULL, NULL);
  g_clear_object(&portal_bus);
  if (!g_hash_table_size(prompts) && !pending_calls) g_clear_pointer(&prompts, g_hash_table_unref);
}
