#include "data.h"

#include <string.h>

typedef struct {
  struct wl_data_source *object;
  struct wl_surface *icon;
  int token;
  char *text, *uri;
  bool target;
  uint32_t action;
} DragSource;

static GList *sources;

static void paint_icon(DragSource *drag) {
  if (!drag->icon) return;
  bool copy = drag->target && drag->action == WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY;
  struct wl_cursor *cursor = wl_cursor_theme_get_cursor(mx_wl.cursor_theme,
    copy ? "dnd-copy" : "dnd-none");
  if (!cursor || !cursor->image_count) return;
  struct wl_cursor_image *image = cursor->images[0];
  struct wl_buffer *buffer = wl_cursor_image_get_buffer(image);
  if (!buffer) return;
  wl_surface_attach(drag->icon, buffer, 0, 0);
  wl_surface_damage(drag->icon, 0, 0, INT32_MAX, INT32_MAX);
  wl_surface_commit(drag->icon);
}

static void close_icon(DragSource *drag) {
  if (!drag->icon) return;
  wl_surface_destroy(drag->icon);
  drag->icon = NULL;
}

static void free_source(DragSource *drag) {
  sources = g_list_remove(sources, drag);
  close_icon(drag);
  wl_data_source_destroy(drag->object);
  g_free(drag->text);
  g_free(drag->uri);
  g_free(drag);
}

static void target(void *data, struct wl_data_source *source, const char *mime) {
  (void)source;
  DragSource *drag = data;
  drag->target = mime != NULL;
  paint_icon(drag);
}

static void send(void *data, struct wl_data_source *source, const char *mime, int32_t fd) {
  (void)source;
  DragSource *drag = data;
  bool text = !strcmp(mime, mx_wl_plain_utf8) || !strcmp(mime, mx_wl_plain);
  mx_wl_send_bytes(fd, text ? drag->text : !strcmp(mime, mx_wl_uri_list) ? drag->uri : NULL);
}

static void finished(void *data, struct wl_data_source *source) {
  (void)source;
  free_source(data);
}

static void dropped(void *data, struct wl_data_source *source) {
  (void)source;
  close_icon(data);
}

static void action(void *data, struct wl_data_source *source, uint32_t action) {
  (void)source;
  DragSource *drag = data;
  drag->action = action;
  paint_icon(drag);
}

static const struct wl_data_source_listener listener = {
  .target = target, .send = send, .cancelled = finished, .dnd_drop_performed = dropped,
  .dnd_finished = finished, .action = action,
};

bool mx_wl_drag_supported(void) {
  return mx_wl.data_device && mx_wl.pointer &&
    wl_data_device_manager_get_version(mx_wl.data_manager) >= WL_DATA_SOURCE_SET_ACTIONS_SINCE_VERSION;
}

bool mx_wl_drag_export(MxWindow *window, const char *text, const char *path) {
  if (!mx_wl_drag_supported() || mx_wl.pointed != window || !mx_wl.drag_serial ||
      (!text && !path)) return false;
  char *uri = mx_drag_file_uri(path);
  if (path && !uri) return false;
  struct wl_data_source *source = wl_data_device_manager_create_data_source(mx_wl.data_manager);
  if (!source) {
    g_free(uri);
    return false;
  }
  DragSource *drag = g_new0(DragSource, 1);
  *drag = (DragSource){.object = source, .token = window->token,
    .text = text ? g_utf8_make_valid(text, -1) : NULL, .uri = uri};
  sources = g_list_prepend(sources, drag);
  wl_data_source_add_listener(source, &listener, drag);
  if (text) {
    wl_data_source_offer(source, mx_wl_plain_utf8);
    wl_data_source_offer(source, mx_wl_plain);
  }
  if (uri) wl_data_source_offer(source, mx_wl_uri_list);
  wl_data_source_set_actions(source, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
  if (mx_wl.cursor_theme) drag->icon = wl_compositor_create_surface(mx_wl.compositor);
  wl_data_device_start_drag(mx_wl.data_device, source,
    mx_wl_window(window)->surface, drag->icon, mx_wl.drag_serial);
  mx_wl.drag_serial = 0;
  paint_icon(drag);
  mx_wl_flush();
  return true;
}

void mx_wl_source_close(void) {
  while (sources) free_source(sources->data);
}

void mx_wl_source_forget(MxWindow *window) {
  for (GList *node = sources; node;) {
    DragSource *drag = node->data;
    node = node->next;
    if (drag->token == window->token) free_source(drag);
  }
}
