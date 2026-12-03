#include "data.h"

#include <errno.h>
#include <unistd.h>

typedef struct {
  MxWlOffer *offer;
  int token, fd;
  float x, y;
  gint64 deadline;
  GString *bytes;
} Drop;

static void free_drop(void *data) {
  Drop *drop = data;
  close(drop->fd);
  mx_wl_offer_free(drop->offer);
  g_string_free(drop->bytes, TRUE);
  g_free(drop);
}

void mx_wl_drop_open(void) { mx_wl.drops = g_ptr_array_new_with_free_func(free_drop); }

static void clear(void) {
  MxWindow *window = mx_wl.drop_window;
  if (mx_wl.drag) g_ptr_array_remove_fast(mx_wl.offers, mx_wl.drag);
  mx_wl.drag = NULL;
  mx_wl.drop_window = NULL;
  if (window && !window->closing)
    window->event(window->token, MX_DROP_LEAVE, mx_wl.drop_x, mx_wl.drop_y, 0, 0, 0, 0, NULL);
}

void mx_wl_drop_close(void) {
  clear();
  g_clear_pointer(&mx_wl.drops, g_ptr_array_unref);
}

void mx_wl_drop_forget(MxWindow *window) {
  if (mx_wl.drop_window == window) clear();
  if (!mx_wl.drops) return;
  for (guint i = mx_wl.drops->len; i > 0; i--) {
    Drop *drop = g_ptr_array_index(mx_wl.drops, i - 1);
    if (drop->token == window->token) g_ptr_array_remove_index_fast(mx_wl.drops, i - 1);
  }
}

static void update_target(void) {
  MxWlOffer *offer = mx_wl.drag;
  MxWindow *window = mx_wl.drop_window;
  if (!offer) return;
  int offered = (offer->files ? MX_ACCEPT_FILE : 0) | (offer->text ? MX_ACCEPT_TEXT : 0);
  int accepted = window && !window->closing ? window->event(window->token, MX_DROP_OVER,
    mx_wl.drop_x, mx_wl.drop_y, 0, 0, offered, 0, NULL) & offered : 0;
  const char *type = accepted & MX_ACCEPT_FILE ? offer->files
    : accepted & MX_ACCEPT_TEXT ? offer->text : NULL;
  if (offer->accepted != type) {
    offer->accepted = type;
    wl_data_offer_accept(offer->object, mx_wl.drop_serial, type);
  }
}

void mx_wl_drop_enter(void *data, struct wl_data_device *device, uint32_t serial,
                      struct wl_surface *surface, wl_fixed_t x, wl_fixed_t y,
                      struct wl_data_offer *object) {
  (void)data; (void)device;
  clear();
  if (!object) return;
  mx_wl.drag = wl_data_offer_get_user_data(object);
  mx_wl.drop_window = mx_wl_find(surface);
  mx_wl.drop_serial = serial;
  mx_wl.drop_x = wl_fixed_to_double(x);
  mx_wl.drop_y = wl_fixed_to_double(y);
  if (wl_data_offer_get_version(object) >= WL_DATA_OFFER_SET_ACTIONS_SINCE_VERSION)
    wl_data_offer_set_actions(object, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY,
      WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
  update_target();
}

void mx_wl_drop_leave(void *data, struct wl_data_device *device) {
  (void)data; (void)device;
  clear();
}

void mx_wl_drop_motion(void *data, struct wl_data_device *device, uint32_t time,
                       wl_fixed_t x, wl_fixed_t y) {
  (void)data; (void)device; (void)time;
  mx_wl.drop_x = wl_fixed_to_double(x);
  mx_wl.drop_y = wl_fixed_to_double(y);
  update_target();
}

void mx_wl_drop_take(void *data, struct wl_data_device *device) {
  (void)data; (void)device;
  MxWlOffer *offer = mx_wl.drag;
  MxWindow *window = mx_wl.drop_window;
  guint index;
  if (offer && offer->accepted && window && !window->closing &&
      g_ptr_array_find(mx_wl.offers, offer, &index)) {
    int fd = mx_wl_offer_pipe(offer, offer->accepted);
    if (fd >= 0) {
      g_ptr_array_steal_index_fast(mx_wl.offers, index);
      mx_wl.drag = NULL;
      Drop *drop = g_new(Drop, 1);
      *drop = (Drop){.offer = offer, .token = window->token, .fd = fd,
        .x = mx_wl.drop_x, .y = mx_wl.drop_y,
        .deadline = g_get_monotonic_time() + G_TIME_SPAN_SECOND, .bytes = g_string_new(NULL)};
      // a source in this process must get its send event before the pipe can close.
      g_ptr_array_add(mx_wl.drops, drop);
    }
  }
  clear();
}

int mx_wl_drop_poll(GArray *fds, int timeout) {
  gint64 now = g_get_monotonic_time();
  for (guint i = 0; mx_wl.drops && i < mx_wl.drops->len; i++) {
    const Drop *drop = g_ptr_array_index(mx_wl.drops, i);
    struct pollfd fd = {.fd = drop->fd, .events = POLLIN};
    g_array_append_val(fds, fd);
    int left = (int)MAX(0, (drop->deadline - now + 999) / 1000);
    timeout = timeout < 0 ? left : MIN(timeout, left);
  }
  return timeout;
}

static void deliver(Drop *drop) {
  MxWindow *window = mx_find_window(drop->token);
  if (!window) return;
  MxWlOffer *offer = drop->offer;
  char *value = g_utf8_make_valid(drop->bytes->str, drop->bytes->len);
  bool handled = offer->accepted == offer->files ? mx_drop_uris(window, drop->x, drop->y, value)
    : window->event(drop->token, MX_DROP_TEXT, drop->x, drop->y, 0, 0, 0, 0, value) != 0;
  if (handled && offer->action &&
      wl_data_offer_get_version(offer->object) >= WL_DATA_OFFER_FINISH_SINCE_VERSION)
    wl_data_offer_finish(offer->object);
  g_free(value);
}

enum Read { KEEP, FINISHED, FAILED };

static enum Read read_drop(Drop *drop, short events) {
  if (events & (POLLERR | POLLNVAL)) return FAILED;
  if (events & (POLLIN | POLLHUP)) {
    char bytes[8192];
    for (int i = 0; i < 16; i++) {
      ssize_t count = read(drop->fd, bytes, sizeof(bytes));
      if (count == 0) return FINISHED;
      if (count < 0) {
        if (errno == EINTR) continue;
        if (errno == EAGAIN) break;
        return FAILED;
      }
      g_string_append_len(drop->bytes, bytes, count);
      drop->deadline = g_get_monotonic_time() + G_TIME_SPAN_SECOND;
    }
  }
  return drop->deadline <= g_get_monotonic_time() ? FAILED : KEEP;
}

void mx_wl_drop_ready(const struct pollfd *fds) {
  for (guint i = mx_wl.drops ? mx_wl.drops->len : 0; i > 0; i--) {
    Drop *drop = g_ptr_array_index(mx_wl.drops, i - 1);
    enum Read result = read_drop(drop, fds[i - 1].revents);
    if (result == KEEP) continue;
    g_ptr_array_steal_index_fast(mx_wl.drops, i - 1);
    if (result == FINISHED) deliver(drop);
    free_drop(drop);
  }
}
