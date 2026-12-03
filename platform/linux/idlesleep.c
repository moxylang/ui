#include "window.h"
#include <gio/gio.h>

static const char portal[] = "org.freedesktop.portal.Desktop";
static const char desktop[] = "/org/freedesktop/portal/desktop";
static const char request_interface[] = "org.freedesktop.portal.Request";

typedef struct {
  GDBusConnection *bus;
  char *path;
} IdleSleepActivity;

typedef struct {
  MxIdleSleepResult complete;
  GCancellable *cancel;
  IdleSleepActivity *activity;
  char *reason;
  char *early_path;
  guint subscription, timeout;
  int response;
  bool replied;
} IdleSleepRequest;

static GHashTable *requests;
static unsigned callbacks;

bool mx_idle_sleep_pending(void) {
  return callbacks || (requests && g_hash_table_size(requests));
}

static void close_activity(GTask *task, gpointer source, gpointer data, GCancellable *cancel) {
  (void)source; (void)cancel;
  IdleSleepActivity *activity = data;
  GDBusConnection *bus = activity->bus;
  if (activity->path && !g_dbus_connection_is_closed(bus)) {
    g_dbus_connection_call(bus, portal, activity->path, request_interface, "Close", NULL, NULL,
      G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, NULL, NULL, NULL);
    g_dbus_connection_flush_sync(bus, NULL, NULL);
  }
  g_dbus_connection_close_sync(bus, NULL, NULL);
  g_object_unref(bus);
  g_free(activity->path);
  g_free(activity);
  g_task_return_boolean(task, TRUE);
}

void mxp_release_idle_sleep(void *handle) {
  if (!handle) return;
  // run cleanup independently of the UI loop, including while it's shutting down
  // a private bus connection also ends any request that raced with Close
  GTask *task = g_task_new(NULL, NULL, NULL, NULL);
  g_task_set_task_data(task, handle, NULL);
  g_task_run_in_thread(task, close_activity);
  g_object_unref(task);
}

int mxp_idle_sleep_active(void *handle) {
  IdleSleepActivity *activity = handle;
  return activity && !g_dbus_connection_is_closed(activity->bus);
}

static IdleSleepRequest *find_request(gpointer key) {
  return requests ? g_hash_table_lookup(requests, key) : NULL;
}

static void finish_request(gpointer key, bool granted, const char *error) {
  IdleSleepRequest *request = find_request(key);
  if (!request) return;
  g_hash_table_remove(requests, key);
  if (!g_hash_table_size(requests)) g_clear_pointer(&requests, g_hash_table_unref);

  g_cancellable_cancel(request->cancel);
  g_object_unref(request->cancel);
  if (request->timeout) g_source_remove(request->timeout);
  IdleSleepActivity *activity = request->activity;
  if (request->subscription) g_dbus_connection_signal_unsubscribe(activity->bus, request->subscription);
  MxIdleSleepResult complete = request->complete;
  g_free(request->reason);
  g_free(request->early_path);
  g_free(request);
  if (!granted) {
    mxp_release_idle_sleep(activity);
    activity = NULL;
  }
  if (complete) complete(GPOINTER_TO_INT(key), activity, error);
}

void mxp_cancel_idle_sleep(int id) {
  gpointer key = GINT_TO_POINTER(id);
  IdleSleepRequest *request = find_request(key);
  if (!request) return;
  request->complete = NULL;
  finish_request(key, false, NULL);
}

static gboolean timed_out(gpointer key) {
  IdleSleepRequest *request = find_request(key);
  request->timeout = 0;
  finish_request(key, false, "The desktop portal did not answer the idle sleep request.");
  return G_SOURCE_REMOVE;
}

static void check_response(gpointer key, IdleSleepRequest *request) {
  if (!request->replied || request->response < 0) return;
  const char *error = NULL;
  if (request->response == 1) error = "The idle sleep request was cancelled.";
  else if (request->response != 0) error = "The desktop portal declined the idle sleep request.";
  finish_request(key, error == NULL, error);
}

static void portal_response(GDBusConnection *bus, const char *sender, const char *path,
    const char *interface, const char *signal, GVariant *reply, gpointer key) {
  (void)bus; (void)sender; (void)interface; (void)signal;
  IdleSleepRequest *request = find_request(key);
  if (!request || !g_variant_is_of_type(reply, G_VARIANT_TYPE("(ua{sv})"))) return;
  if (request->replied) {
    if (!g_str_equal(path, request->activity->path)) return;
  } else {
    // the private connection has one request, so the reply can validate an early signal
    g_free(request->early_path);
    request->early_path = g_strdup(path);
  }
  guint32 response;
  g_variant_get_child(reply, 0, "u", &response);
  request->response = response <= 1 ? (int)response : 2;
  check_response(key, request);
}

static void portal_replied(GObject *source, GAsyncResult *result, gpointer key) {
  callbacks--;
  GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, NULL);
  IdleSleepRequest *request = find_request(key);
  if (request && !reply) {
    finish_request(key, false, "The desktop portal could not start an idle sleep request.");
  } else if (request) {
    const char *path;
    g_variant_get(reply, "(&o)", &path);
    if (!g_str_equal(path, request->activity->path)) {
      g_free(request->activity->path);
      request->activity->path = g_strdup(path);
    }
    if (g_strcmp0(path, request->early_path) != 0) request->response = -1;
    request->replied = true;
    check_response(key, request);
  }
  if (reply) g_variant_unref(reply);
}

static void portal_connected(GObject *source, GAsyncResult *result, gpointer key) {
  (void)source;
  callbacks--;
  GDBusConnection *bus = g_dbus_connection_new_for_address_finish(result, NULL);
  IdleSleepRequest *request = find_request(key);
  if (!request) {
    if (bus) {
      g_dbus_connection_close(bus, NULL, NULL, NULL);
      g_object_unref(bus);
    }
    return;
  }
  if (!bus) {
    finish_request(key, false, "The desktop session bus is unavailable.");
    return;
  }
  IdleSleepActivity *activity = g_new0(IdleSleepActivity, 1);
  activity->bus = bus;
  request->activity = activity;
  char *sender = g_strdup(g_dbus_connection_get_unique_name(bus) + 1);
  g_strdelimit(sender, ".", '_');
  char *token = g_strdup_printf("moxy_%08x_%08x", g_random_int(), g_random_int());
  activity->path = g_strdup_printf("%s/request/%s/%s", desktop, sender, token);
  g_free(sender);

  request->subscription = g_dbus_connection_signal_subscribe(bus, portal, request_interface,
    "Response", NULL, NULL, G_DBUS_SIGNAL_FLAGS_NONE, portal_response, key, NULL);
  GVariantBuilder options;
  g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
  g_variant_builder_add(&options, "{sv}", "handle_token", g_variant_new_string(token));
  g_variant_builder_add(&options, "{sv}", "reason", g_variant_new_string(request->reason));
  g_free(token);
  enum { INHIBIT_SUSPEND = 4 };
  callbacks++;
  g_dbus_connection_call(bus, portal, desktop, "org.freedesktop.portal.Inhibit", "Inhibit",
    g_variant_new("(sua{sv})", "", INHIBIT_SUSPEND, &options), G_VARIANT_TYPE("(o)"),
    G_DBUS_CALL_FLAGS_NONE, -1, request->cancel, portal_replied, key);
}

void mxp_inhibit_idle_sleep(int id, const char *reason, MxIdleSleepResult complete) {
  gpointer key = GINT_TO_POINTER(id);
  IdleSleepRequest *request = g_new0(IdleSleepRequest, 1);
  request->complete = complete;
  request->cancel = g_cancellable_new();
  request->reason = g_strdup(reason);
  request->response = -1;
  if (!requests) requests = g_hash_table_new(g_direct_hash, g_direct_equal);
  g_hash_table_insert(requests, key, request);
  request->timeout = g_timeout_add(10000, timed_out, key);

  const char *address = g_getenv("DBUS_SESSION_BUS_ADDRESS");
  char *fallback = NULL;
  if (!address || !*address) {
    char *path = g_build_filename(g_get_user_runtime_dir(), "bus", NULL);
    char *escaped = g_dbus_address_escape_value(path);
    fallback = g_strconcat("unix:path=", escaped, NULL);
    g_free(path);
    g_free(escaped);
    address = fallback;
  }
  callbacks++;
  g_dbus_connection_new_for_address(address, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
    G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, request->cancel, portal_connected, key);
  g_free(fallback);
}
