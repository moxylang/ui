#define _GNU_SOURCE
#include "data.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>

const char mx_wl_plain_utf8[] = "text/plain;charset=utf-8";
const char mx_wl_plain[] = "text/plain";
const char mx_wl_uri_list[] = "text/uri-list";
static const char mime_png[] = "image/png";

static void offer_type(void *data, struct wl_data_offer *object, const char *mime) {
  (void)object;
  MxWlOffer *offer = data;
  if (!strcmp(mime, mime_png)) offer->png = true;
  if (!strcmp(mime, mx_wl_uri_list) && !offer->files) offer->files = g_strdup(mime);
  int rank = !g_ascii_strcasecmp(mime, mx_wl_plain_utf8) ? 3 : !strcmp(mime, "UTF8_STRING") ? 2
    : !strcmp(mime, mx_wl_plain) ? 1 : 0;
  if (rank > offer->text_rank) {
    g_free(offer->text);
    offer->text = g_strdup(mime);
    offer->text_rank = rank;
  }
}

static void offer_actions(void *data, struct wl_data_offer *object, uint32_t actions) {
  (void)data; (void)object; (void)actions;
}

static void offer_action(void *data, struct wl_data_offer *object, uint32_t action) {
  (void)object;
  ((MxWlOffer *)data)->action = action;
}

static const struct wl_data_offer_listener offer_listener = {
  .offer = offer_type, .source_actions = offer_actions, .action = offer_action,
};

void mx_wl_offer_free(void *data) {
  MxWlOffer *offer = data;
  wl_data_offer_destroy(offer->object);
  g_free(offer->text);
  g_free(offer->files);
  g_free(offer);
}

static void data_offer(void *data, struct wl_data_device *device, struct wl_data_offer *object) {
  (void)data; (void)device;
  MxWlOffer *offer = g_new0(MxWlOffer, 1);
  offer->object = object;
  g_ptr_array_add(mx_wl.offers, offer);
  wl_data_offer_add_listener(object, &offer_listener, offer);
}

static void data_selection(void *data, struct wl_data_device *device, struct wl_data_offer *object) {
  (void)data; (void)device;
  MxWlOffer *offer = object ? wl_data_offer_get_user_data(object) : NULL;
  if (mx_wl.selection && mx_wl.selection != offer) g_ptr_array_remove_fast(mx_wl.offers, mx_wl.selection);
  mx_wl.selection = offer;
}

static int deadline_left(gint64 deadline) {
  return (int)MAX(0, (deadline - g_get_monotonic_time() + 999) / 1000);
}

static bool readable(int fd, short mask, gint64 deadline) {
  struct pollfd socket = { .fd = fd, .events = mask };
  for (;;) {
    int left = deadline_left(deadline);
    if (!left) return false;
    int ready = poll(&socket, 1, left);
    if (ready < 0 && errno == EINTR) continue;
    return ready > 0 && (socket.revents & (mask | POLLHUP));
  }
}

int mx_wl_offer_pipe(MxWlOffer *offer, const char *mime) {
  if (!offer || !mime) return -1;
  int stream[2];
  if (pipe2(stream, O_CLOEXEC) < 0) return -1;
  if (fcntl(stream[0], F_SETFL, O_NONBLOCK) < 0) {
    close(stream[0]);
    close(stream[1]);
    return -1;
  }

  wl_data_offer_receive(offer->object, mime, stream[1]);
  close(stream[1]);
  return stream[0];
}

static GBytes *receive(MxWlOffer *offer, const char *mime, size_t limit) {
  int fd = mx_wl_offer_pipe(offer, mime);
  if (fd < 0) return NULL;
  gint64 deadline = g_get_monotonic_time() + G_TIME_SPAN_SECOND;
  while (wl_display_flush(mx_wl.display) < 0) {
    if (errno == EAGAIN && readable(wl_display_get_fd(mx_wl.display), POLLOUT, deadline)) continue;
    close(fd);
    return NULL;
  }

  char block[8192];
  GString *result = g_string_new(NULL);
  bool finished = false;
  while (readable(fd, POLLIN, deadline)) {
    ssize_t bytes = read(fd, block, sizeof(block));
    if (bytes == 0) { finished = true; break; }
    if (bytes < 0 && (errno == EINTR || errno == EAGAIN)) continue;
    if (bytes < 0 || (size_t)bytes > limit - result->len) break;
    g_string_append_len(result, block, bytes);
    deadline = g_get_monotonic_time() + G_TIME_SPAN_SECOND;
  }
  close(fd);
  if (finished) return g_string_free_to_bytes(result);
  g_string_free(result, TRUE);
  return NULL;
}

typedef struct { GBytes *value; int fd; } Send;

static gpointer write_source(gpointer data) {
  Send *send = data;
  // a clipboard reader can close its pipe at any point.
  sigset_t blocked;
  sigemptyset(&blocked);
  sigaddset(&blocked, SIGPIPE);
  pthread_sigmask(SIG_BLOCK, &blocked, NULL);
  size_t length = 0, at = 0;
  const uint8_t *value = g_bytes_get_data(send->value, &length);
  if (fcntl(send->fd, F_SETFL, O_NONBLOCK) >= 0) {
    while (at < length) {
      ssize_t wrote = write(send->fd, value + at, length - at);
      if (wrote < 0 && errno == EINTR) continue;
      if (wrote < 0 && errno == EAGAIN &&
          readable(send->fd, POLLOUT, g_get_monotonic_time() + G_TIME_SPAN_SECOND)) continue;
      if (wrote <= 0) break;
      at += wrote;
    }
  }
  close(send->fd);
  g_bytes_unref(send->value);
  g_free(send);
  return NULL;
}

static void send_payload(int fd, GBytes *value) {
  if (!value) {
    close(fd);
    return;
  }
  Send *send = g_new(Send, 1);
  *send = (Send){.value = g_bytes_ref(value), .fd = fd};
  g_thread_unref(g_thread_new("moxy-wayland-data", write_source, send));
}

void mx_wl_send_bytes(int fd, const char *value) {
  GBytes *bytes = value ? g_bytes_new(value, strlen(value)) : NULL;
  send_payload(fd, bytes);
  g_clear_pointer(&bytes, g_bytes_unref);
}

static void source_send(void *data, struct wl_data_source *source, const char *mime, int32_t fd) {
  (void)data;
  if (mx_wl.source == source && !strcmp(mime, mime_png)) {
    send_payload(fd, mx_wl.clipboard_png);
    return;
  }
  bool text = !strcmp(mime, mx_wl_plain_utf8) || !strcmp(mime, mx_wl_plain);
  mx_wl_send_bytes(fd, mx_wl.source == source && text ? mx_wl.clipboard : NULL);
}

static void clear_clipboard(void) {
  g_clear_pointer(&mx_wl.clipboard, g_free);
  g_clear_pointer(&mx_wl.clipboard_png, g_bytes_unref);
}

static void source_cancelled(void *data, struct wl_data_source *source) {
  (void)data;
  if (source == mx_wl.source) {
    mx_wl.source = NULL;
    if (!mx_wl.pending_clipboard) clear_clipboard();
  }
  wl_data_source_destroy(source);
}

static void source_target(void *data, struct wl_data_source *source, const char *mime) {
  (void)data; (void)source; (void)mime;
}

static const struct wl_data_source_listener source_listener = {
  .target = source_target, .send = source_send, .cancelled = source_cancelled,
};

static void publish_clipboard(void) {
  if (!mx_wl.pending_clipboard || !mx_wl.data_device || !mx_wl.input_serial) return;
  struct wl_data_source *old = mx_wl.source;
  mx_wl.source = wl_data_device_manager_create_data_source(mx_wl.data_manager);
  wl_data_source_add_listener(mx_wl.source, &source_listener, NULL);
  if (mx_wl.clipboard_png) {
    wl_data_source_offer(mx_wl.source, mime_png);
  } else {
    wl_data_source_offer(mx_wl.source, mx_wl_plain_utf8);
    wl_data_source_offer(mx_wl.source, mx_wl_plain);
  }
  wl_data_device_set_selection(mx_wl.data_device, mx_wl.source, mx_wl.input_serial);
  if (old) wl_data_source_destroy(old);
  mx_wl.pending_clipboard = false;
  mx_wl_flush();
}

void mx_wl_input_serial(uint32_t serial) {
  mx_wl.input_serial = serial;
  publish_clipboard();
}

void mx_wl_clipboard_write(const char *text) {
  clear_clipboard();
  mx_wl.clipboard = g_utf8_make_valid(text ? text : "", -1);
  mx_wl.pending_clipboard = true;
  publish_clipboard();
}

const char *mx_wl_clipboard_read(void) {
  if (mx_wl.source || mx_wl.pending_clipboard) return mx_wl.clipboard;
  g_clear_pointer(&mx_wl.paste, g_free);
  if (mx_wl.selection) {
    GBytes *bytes = receive(mx_wl.selection, mx_wl.selection->text, G_MAXSIZE);
    if (bytes) {
      gsize length = 0;
      const char *data = g_bytes_get_data(bytes, &length);
      mx_wl.paste = g_utf8_make_valid(data ? data : "", length);
      g_bytes_unref(bytes);
    }
  }
  return mx_wl.paste;
}

void mx_wl_image_clipboard(int request, const uint8_t *png, size_t length,
                           MxClipboardResult complete) {
  if (!mx_wl.data_device) {
    complete(request, MX_CLIP_UNAVAILABLE, NULL, 0);
    return;
  }
  if (png) {
    if (!mx_wl.input_serial) {
      complete(request, MX_CLIP_DENIED, NULL, 0);
      return;
    }
    clear_clipboard();
    mx_wl.clipboard_png = g_bytes_new(png, length);
    mx_wl.pending_clipboard = true;
    publish_clipboard();
    complete(request, MX_CLIP_PNG, NULL, 0);
    return;
  }
  GBytes *bytes = NULL;
  if (mx_wl.source || mx_wl.pending_clipboard) {
    if (mx_wl.clipboard_png) bytes = g_bytes_ref(mx_wl.clipboard_png);
  } else if (mx_wl.selection && mx_wl.selection->png) {
    bytes = receive(mx_wl.selection, mime_png, MX_CLIPBOARD_LIMIT);
  }
  length = 0;
  const uint8_t *data = bytes ? g_bytes_get_data(bytes, &length) : NULL;
  complete(request, length ? MX_CLIP_PNG : MX_CLIP_EMPTY, data, length);
  g_clear_pointer(&bytes, g_bytes_unref);
}

static const struct wl_data_device_listener device_listener = {
  .data_offer = data_offer, .enter = mx_wl_drop_enter, .leave = mx_wl_drop_leave,
  .motion = mx_wl_drop_motion, .drop = mx_wl_drop_take, .selection = data_selection,
};

void mx_wl_data_open(void) {
  if (!mx_wl.seat || !mx_wl.data_manager || mx_wl.data_device) return;
  mx_wl.offers = g_ptr_array_new_with_free_func(mx_wl_offer_free);
  mx_wl_drop_open();
  mx_wl.data_device = wl_data_device_manager_get_data_device(mx_wl.data_manager, mx_wl.seat);
  wl_data_device_add_listener(mx_wl.data_device, &device_listener, NULL);
}

void mx_wl_data_forget(MxWindow *window) {
  mx_wl_drop_forget(window);
  mx_wl_source_forget(window);
}

void mx_wl_data_close(void) {
  mx_wl_drop_close();
  mx_wl_source_close();
  if (mx_wl.data_device) {
    if (wl_data_device_get_version(mx_wl.data_device) >= WL_DATA_DEVICE_RELEASE_SINCE_VERSION)
      wl_data_device_release(mx_wl.data_device);
    else wl_data_device_destroy(mx_wl.data_device);
  }
  if (mx_wl.source) wl_data_source_destroy(mx_wl.source);
  g_clear_pointer(&mx_wl.offers, g_ptr_array_unref);
  clear_clipboard();
  g_clear_pointer(&mx_wl.paste, g_free);
  mx_wl.data_device = NULL;
  mx_wl.source = NULL;
  mx_wl.selection = NULL;
  mx_wl.pending_clipboard = false;
}
