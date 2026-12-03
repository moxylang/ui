#include "window.h"

#include <gio/gio.h>

static const char portal[] = "org.freedesktop.portal.Desktop";
static const char path[] = "/org/freedesktop/portal/desktop";
static const char settings[] = "org.freedesktop.portal.Settings";
static const char appearance[] = "org.freedesktop.appearance";
static const char scheme[] = "color-scheme";

static void (*appearance_changed)(void);
static guint watch, subscription, revision;
static int current;
static GDBusConnection *bus;
static GCancellable *reading;

static void set_appearance(int value) {
  if (current == value) return;
  current = value;
  if (appearance_changed) appearance_changed();
}

static bool color_scheme(GVariant *value, int *result) {
  while (g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
    GVariant *inner = g_variant_get_variant(value);
    g_variant_unref(value);
    value = inner;
  }
  bool valid = g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32);
  if (valid) *result = g_variant_get_uint32(value) == 1 ? MX_APPEARANCE_DARK : MX_APPEARANCE_LIGHT;
  g_variant_unref(value);
  return valid;
}

static void stop_read(void) {
  revision++;
  if (reading) g_cancellable_cancel(reading);
  g_clear_object(&reading);
}

static void forget_portal(void) {
  stop_read();
  if (subscription) g_dbus_connection_signal_unsubscribe(bus, subscription);
  subscription = 0;
  g_clear_object(&bus);
}

static void received(GObject *source, GAsyncResult *result, gpointer cookie) {
  GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, NULL);
  if (GPOINTER_TO_UINT(cookie) == revision) {
    g_clear_object(&reading);
    int value;
    if (reply && color_scheme(g_variant_get_child_value(reply, 0), &value)) set_appearance(value);
  }
  g_clear_pointer(&reply, g_variant_unref);
}

static void setting_changed(GDBusConnection *connection, const char *sender, const char *object,
  const char *interface, const char *member, GVariant *parameters, gpointer data) {
  (void)connection; (void)sender; (void)object; (void)interface; (void)member; (void)data;
  if (!g_variant_is_of_type(parameters, G_VARIANT_TYPE("(ssv)"))) return;
  const char *group, *key;
  GVariant *raw;
  g_variant_get(parameters, "(&s&s@v)", &group, &key, &raw);
  if (!g_str_equal(group, appearance) || !g_str_equal(key, scheme)) {
    g_variant_unref(raw);
    return;
  }
  int value;
  if (!color_scheme(raw, &value)) return;
  // a newer signal takes precedence over an outstanding initial read
  stop_read();
  set_appearance(value);
}

static void portal_ready(GDBusConnection *connection, const char *name, const char *owner, gpointer data) {
  (void)name; (void)data;
  forget_portal();
  bus = g_object_ref(connection);
  subscription = g_dbus_connection_signal_subscribe(bus, owner, settings, "SettingChanged", path,
    appearance, G_DBUS_SIGNAL_FLAGS_NONE, setting_changed, NULL, NULL);
  reading = g_cancellable_new();
  g_dbus_connection_call(bus, owner, path, settings, "Read", g_variant_new("(ss)", appearance, scheme),
    G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 3000, reading, received, GUINT_TO_POINTER(revision));
}

static void portal_gone(GDBusConnection *connection, const char *name, gpointer data) {
  (void)connection; (void)name; (void)data;
  forget_portal();
  set_appearance(MX_APPEARANCE_LIGHT);
}

int mxp_appearance(void) { return current; }
void mxp_set_appearance(int value) { (void)value; }
bool mx_settings_watched(void) { return watch != 0; }

void mxp_watch_appearance(void (*changed)(void)) {
  appearance_changed = changed;
  if (changed && !watch) {
    watch = g_bus_watch_name(G_BUS_TYPE_SESSION, portal, G_BUS_NAME_WATCHER_FLAGS_AUTO_START,
      portal_ready, portal_gone, NULL, NULL);
  } else if (!changed && watch) {
    g_bus_unwatch_name(watch);
    watch = 0;
    forget_portal();
    current = MX_APPEARANCE_LIGHT;
  }
}
