#include "window.h"

#include <gio/gio.h>

static unsigned pending;

bool mx_launch_pending(void) { return pending != 0; }

static void launched(GObject *source, GAsyncResult *result, gpointer data) {
  (void)source;
  (void)data;
  pending--;
  if (!g_app_info_launch_default_for_uri_finish(result, NULL))
    g_printerr("Moxy UI: the desktop could not open the requested URL or file.\n");
}

static void launch_uri(const char *uri) {
  pending++;
  g_app_info_launch_default_for_uri_async(uri, NULL, NULL, launched, NULL);
}

static void open_parent(GFile *file) {
  GFile *parent = g_file_get_parent(file);
  char *uri = g_file_get_uri(parent ? parent : file);
  launch_uri(uri);
  g_free(uri);
  g_clear_object(&parent);
}

static void revealed(GObject *source, GAsyncResult *result, gpointer data) {
  GFile *file = data;
  GVariant *answer = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, NULL);
  if (answer) g_variant_unref(answer);
  else open_parent(file);
  g_object_unref(file);
  pending--;
}

static void reveal_on_bus(GObject *source, GAsyncResult *result, gpointer data) {
  (void)source;
  GFile *file = data;
  GDBusConnection *bus = g_bus_get_finish(result, NULL);
  if (!bus) {
    open_parent(file);
    g_object_unref(file);
    pending--;
    return;
  }
  char *uri = g_file_get_uri(file);
  const char *items[] = {uri, NULL};
  g_dbus_connection_call(bus, "org.freedesktop.FileManager1", "/org/freedesktop/FileManager1",
    "org.freedesktop.FileManager1", "ShowItems", g_variant_new("(^ass)", items, ""),
    G_VARIANT_TYPE_UNIT, G_DBUS_CALL_FLAGS_NONE, 3000, NULL, revealed, file);
  g_free(uri);
  g_object_unref(bus);
}

int mxp_open_url(const char *url) {
  if (!url || !*url || !g_utf8_validate(url, -1, NULL)) return 0;
  launch_uri(url);
  return 1;
}

int mxp_open_with_system(const char *path) {
  char *uri = mx_local_file_uri(path);
  if (!uri) return 0;
  launch_uri(uri);
  g_free(uri);
  return 1;
}

int mxp_reveal_path(const char *path) {
  char *uri = mx_local_file_uri(path);
  if (!uri) return 0;
  GFile *file = g_file_new_for_uri(uri);
  g_free(uri);
  pending++;
  g_bus_get(G_BUS_TYPE_SESSION, NULL, reveal_on_bus, file);
  return 1;
}
