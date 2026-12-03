#include "window.h"

#include <gio/gio.h>

static const char *const names[] = {
  "org.freedesktop.UPower.PowerProfiles", "net.hadess.PowerProfiles",
};
static const char *const paths[] = {
  "/org/freedesktop/UPower/PowerProfiles", "/net/hadess/PowerProfiles",
};
static GDBusProxy *profiles[G_N_ELEMENTS(names)];
static GDBusConnection *power_bus;
static GCancellable *starting;
static void (*power_changed)(void);
static void (*sleep_received)(int);
static GDBusProxy *login;
static GCancellable *starting_login;
static char *login_owner;
static unsigned generation;
static int current;

typedef struct { unsigned generation; unsigned index; } ProfileStartup;

static int profile_mode(const char *profile) {
  if (g_str_equal(profile, "power-saver")) return MX_POWER_LOW;
  if (g_str_equal(profile, "balanced")) return MX_POWER_BALANCED;
  if (g_str_equal(profile, "performance")) return MX_POWER_HIGH;
  return MX_POWER_UNKNOWN;
}

static int read_profiles(void) {
  if (!power_bus || g_dbus_connection_is_closed(power_bus)) return MX_POWER_UNKNOWN;
  for (unsigned i = 0; i < G_N_ELEMENTS(profiles); i++) {
    GDBusProxy *proxy = profiles[i];
    if (!proxy) continue;
    g_autofree char *owner = g_dbus_proxy_get_name_owner(proxy);
    if (!owner) continue;
    g_autoptr(GVariant) profile = g_dbus_proxy_get_cached_property(proxy, "ActiveProfile");
    if (profile && g_variant_is_of_type(profile, G_VARIANT_TYPE_STRING))
      return profile_mode(g_variant_get_string(profile, NULL));
  }
  return MX_POWER_UNKNOWN;
}

static void refresh(void) {
  int mode = read_profiles();
  if (mode == current) return;
  current = mode;
  if (power_changed) power_changed();
}

static void refresh_login(void) {
  g_autofree char *owner = login && !g_dbus_connection_is_closed(power_bus)
    ? g_dbus_proxy_get_name_owner(login) : NULL;
  if (g_strcmp0(login_owner, owner) == 0) return;
  g_free(login_owner);
  login_owner = g_steal_pointer(&owner);
  if (sleep_received) sleep_received(login_owner ? MX_SLEEP_READY : MX_SLEEP_UNAVAILABLE);
}

static void login_owner_changed(GObject *proxy, GParamSpec *property, gpointer data) {
  (void)proxy; (void)property; (void)data;
  refresh_login();
}

static void login_signal(GDBusProxy *proxy, const char *sender, const char *member,
                         GVariant *parameters, gpointer data) {
  (void)proxy; (void)data;
  if (!sleep_received || !login_owner || g_strcmp0(sender, login_owner) != 0 ||
      !g_str_equal(member, "PrepareForSleep") ||
      !g_variant_is_of_type(parameters, G_VARIANT_TYPE("(b)"))) return;
  gboolean sleeping;
  g_variant_get(parameters, "(b)", &sleeping);
  sleep_received(sleeping ? MX_WILL_SLEEP : MX_DID_WAKE);
}

static void login_ready(GObject *source, GAsyncResult *result, gpointer data) {
  (void)source;
  g_autoptr(GCancellable) request = data;
  g_autoptr(GDBusProxy) proxy = g_dbus_proxy_new_finish(result, NULL);
  if (request != starting_login) return;
  g_clear_object(&starting_login);
  if (!proxy) return;
  login = g_steal_pointer(&proxy);
  g_signal_connect(login, "notify::g-name-owner", G_CALLBACK(login_owner_changed), NULL);
  g_signal_connect(login, "g-signal", G_CALLBACK(login_signal), NULL);
  refresh_login();
}

static void watch_login(void) {
  if (!sleep_received || !power_bus || g_dbus_connection_is_closed(power_bus) || login || starting_login)
    return;
  starting_login = g_cancellable_new();
  g_dbus_proxy_new(power_bus, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START | G_DBUS_PROXY_FLAGS_DO_NOT_LOAD_PROPERTIES,
    NULL, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager",
    starting_login, login_ready, g_object_ref(starting_login));
}

static void unwatch_login(void) {
  if (starting_login) {
    g_cancellable_cancel(starting_login);
    g_clear_object(&starting_login);
  }
  if (login) g_signal_handlers_disconnect_by_data(login, NULL);
  g_clear_object(&login);
  g_clear_pointer(&login_owner, g_free);
}

static void properties_changed(GDBusProxy *proxy, GVariant *changed, const char *const *invalidated,
                               gpointer data) {
  (void)proxy; (void)changed; (void)invalidated; (void)data;
  refresh();
}

static void owner_changed(GObject *proxy, GParamSpec *property, gpointer data) {
  (void)proxy; (void)property; (void)data;
  refresh();
}

static void proxy_ready(GObject *source, GAsyncResult *result, gpointer data) {
  (void)source;
  g_autofree ProfileStartup *request = data;
  g_autoptr(GDBusProxy) proxy = g_dbus_proxy_new_finish(result, NULL);
  if (!proxy || generation != request->generation || !starting) return;
  profiles[request->index] = g_steal_pointer(&proxy);
  GDBusProxy *live = profiles[request->index];
  g_signal_connect(live, "g-properties-changed", G_CALLBACK(properties_changed), NULL);
  g_signal_connect(live, "notify::g-name-owner", G_CALLBACK(owner_changed), NULL);
  refresh();
}

static void bus_closed(GDBusConnection *bus, gboolean remote, GError *error, gpointer data) {
  (void)remote; (void)error; (void)data;
  if (bus == power_bus) {
    refresh();
    refresh_login();
  }
}

static void bus_ready(GObject *source, GAsyncResult *result, gpointer data) {
  (void)source;
  g_autoptr(GDBusConnection) bus = g_dbus_connection_new_for_address_finish(result, NULL);
  if (!bus || GPOINTER_TO_UINT(data) != generation || !starting) return;
  power_bus = g_steal_pointer(&bus);
  g_signal_connect(power_bus, "closed", G_CALLBACK(bus_closed), NULL);
  watch_login();
  for (unsigned i = 0; i < G_N_ELEMENTS(profiles); i++) {
    ProfileStartup *request = g_new(ProfileStartup, 1);
    *request = (ProfileStartup){generation, i};
    g_dbus_proxy_new(power_bus,
      G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START | G_DBUS_PROXY_FLAGS_GET_INVALIDATED_PROPERTIES,
      NULL, names[i], paths[i], names[i], starting, proxy_ready, request);
  }
}

static void sync_power_bus(void) {
  bool needed = power_changed || sleep_received;
  if (needed && !starting) {
    g_autofree char *address = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
    if (!address) return;
    starting = g_cancellable_new();
    generation++;
    // the shared bus connection can terminate the process if its peer disconnects
    g_dbus_connection_new_for_address(address,
      G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
      NULL, starting, bus_ready, GUINT_TO_POINTER(generation));
  } else if (!needed && starting) {
    generation++;
    g_cancellable_cancel(starting);
    g_clear_object(&starting);
    for (unsigned i = 0; i < G_N_ELEMENTS(profiles); i++) {
      if (profiles[i]) g_signal_handlers_disconnect_by_data(profiles[i], NULL);
      g_clear_object(&profiles[i]);
    }
    if (power_bus) {
      g_signal_handlers_disconnect_by_data(power_bus, NULL);
      if (!g_dbus_connection_is_closed(power_bus)) g_dbus_connection_close(power_bus, NULL, NULL, NULL);
      g_clear_object(&power_bus);
    }
    current = MX_POWER_UNKNOWN;
  }
}

int mxp_power_mode(void) { return current; }
bool mx_power_watched(void) { return starting != NULL; }

void mxp_watch_power(void (*changed)(void)) {
  power_changed = changed;
  sync_power_bus();
}

void mxp_watch_system_sleep(void (*receive)(int)) {
  sleep_received = receive;
  if (!receive) unwatch_login();
  sync_power_bus();
  watch_login();
}
