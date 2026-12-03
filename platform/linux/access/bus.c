#include "index.h"
#include "schema.h"

#include <stdint.h>

MxAxBridge *mx_ax;
static guint generation;

static bool current(gpointer cookie) {
  return mx_ax && GPOINTER_TO_UINT(cookie) == mx_ax->generation;
}

static void embedded(GObject *object, GAsyncResult *result, gpointer cookie) {
  GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(object), result, NULL);
  if (reply) {
    if (current(cookie)) {
      const char *name, *path;
      g_variant_get(reply, "((&s&o))", &name, &path);
      mx_ax->desktop_bus = g_strdup(name);
      mx_ax->desktop_path = g_strdup(path);
    }
    g_variant_unref(reply);
  }
}

static void connected(GObject *object, GAsyncResult *result, gpointer cookie) {
  (void)object;
  GDBusConnection *bus = g_dbus_connection_new_for_address_finish(result, NULL);
  if (!current(cookie)) {
    if (bus) g_object_unref(bus);
    return;
  }
  if (!bus) return;
  mx_ax->bus = bus;
  g_dbus_connection_set_exit_on_close(bus, FALSE);

  GDBusInterfaceInfo *info = g_dbus_node_info_lookup_interface(mx_ax->schema, MX_ATSPI "Cache");
  mx_ax->cache = g_dbus_connection_register_object(bus, MX_AX_CACHE, info, &mx_ax_vtable,
    NULL, NULL, NULL);
  mx_ax_register_all();
  g_dbus_connection_call(bus, "org.a11y.atspi.Registry", MX_AX_ROOT, MX_ATSPI "Socket", "Embed",
    g_variant_new("(@(so))", mx_ax_ref(mx_ax->root)), G_VARIANT_TYPE("((so))"),
    G_DBUS_CALL_FLAGS_NONE, 2000, mx_ax->cancel, embedded, cookie);
}

static void connect_bus(const char *address, gpointer cookie) {
  if (!address || !*address) return;
  g_dbus_connection_new_for_address(address,
    G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
    NULL, mx_ax->cancel, connected, cookie);
}

static void discovered(GObject *object, GAsyncResult *result, gpointer cookie) {
  GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(object), result, NULL);
  if (reply && current(cookie)) {
    const char *address;
    g_variant_get(reply, "(&s)", &address);
    connect_bus(address, cookie);
  }
  if (reply) g_variant_unref(reply);
}

static void session_ready(GObject *object, GAsyncResult *result, gpointer cookie) {
  (void)object;
  GDBusConnection *session = g_bus_get_finish(result, NULL);
  if (!session) return;
  if (current(cookie)) {
    g_dbus_connection_call(session, "org.a11y.Bus", "/org/a11y/bus", "org.a11y.Bus",
      "GetAddress", NULL, G_VARIANT_TYPE("(s)"), G_DBUS_CALL_FLAGS_NONE, 2000,
      mx_ax->cancel, discovered, cookie);
  }
  g_object_unref(session);
}

void mx_ax_start(void) {
  if (mx_ax || g_strcmp0(g_getenv("NO_AT_BRIDGE"), "1") == 0) return;
  const char *address = g_getenv("AT_SPI_BUS_ADDRESS");
  if ((!address || !*address) && !g_getenv("DBUS_SESSION_BUS_ADDRESS")) return;

  MxAxBridge *state = g_new0(MxAxBridge, 1);
  state->schema = g_dbus_node_info_new_for_xml(mx_ax_schema, NULL);
  if (!state->schema) {
    g_free(state);
    return;
  }
  state->context = g_main_context_new();
  state->cancel = g_cancellable_new();
  state->paths = g_hash_table_new(g_str_hash, g_str_equal);
  state->windows = g_hash_table_new(g_direct_hash, g_direct_equal);
  state->generation = ++generation;
  state->app_id = -1;
  mx_ax = state;

  g_main_context_push_thread_default(state->context);
  gpointer cookie = GUINT_TO_POINTER(state->generation);
  if (address && *address) connect_bus(address, cookie);
  else g_bus_get(G_BUS_TYPE_SESSION, state->cancel, session_ready, cookie);
  g_main_context_pop_thread_default(state->context);
}

GMainContext *mx_ax_context(void) { return mx_ax ? mx_ax->context : NULL; }

void mx_ax_pump(void) {
  GMainContext *context = mx_ax_context();
  if (!context) return;
  g_main_context_push_thread_default(context);
  for (unsigned handled = 0; handled < 32 && g_main_context_iteration(context, FALSE); handled++);
  g_main_context_pop_thread_default(context);
}

void mx_ax_stop(void) {
  MxAxBridge *state = mx_ax;
  if (!state) return;
  g_cancellable_cancel(state->cancel);
  mx_ax_tree_free();
  if (state->bus) {
    if (state->cache) g_dbus_connection_unregister_object(state->bus, state->cache);
    g_dbus_connection_close_sync(state->bus, NULL, NULL);
    g_object_unref(state->bus);
  }
  mx_ax = NULL;
  g_hash_table_unref(state->paths);
  g_hash_table_unref(state->windows);
  g_dbus_node_info_unref(state->schema);
  g_object_unref(state->cancel);
  g_main_context_unref(state->context);
  g_free(state->desktop_bus);
  g_free(state->desktop_path);
  g_free(state);
}

void mx_ax_signal(const char *path, const char *interface, const char *name, GVariant *payload) {
  if (mx_ax && mx_ax->bus && !g_dbus_connection_is_closed(mx_ax->bus)) {
    g_dbus_connection_emit_signal(mx_ax->bus, NULL, path, interface, name, payload, NULL);
  } else {
    g_variant_unref(payload);
  }
}

void mx_ax_event(MxAxNode *node, const char *interface, const char *event, const char *detail,
                 int first, int second, GVariant *value) {
  mx_ax_signal(node->path, interface, event, g_variant_new("(siiv@a{sv})",
    detail, first, second, value ? value : g_variant_new_int32(0),
    g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0)));
}
