#include "index.h"

static void geometry(void *data, struct wl_output *object, int32_t x, int32_t y, int32_t width,
                     int32_t height, int32_t subpixel, const char *make, const char *model,
                     int32_t transform) {
  (void)width; (void)height; (void)subpixel; (void)make;
  MxWlOutput *output = data;
  output->x = x;
  output->y = y;
  output->transform = transform;
  g_free(output->model);
  output->model = g_strdup(model);
  if (wl_output_get_version(object) < WL_OUTPUT_DONE_SINCE_VERSION) mx_displays_changed();
}

static void mode(void *data, struct wl_output *object, uint32_t flags, int32_t width,
                 int32_t height, int32_t refresh) {
  if (!(flags & WL_OUTPUT_MODE_CURRENT)) return;
  MxWlOutput *output = data;
  output->width = width;
  output->height = height;
  output->refresh_millihz = MAX(0, refresh);
  if (wl_output_get_version(object) < WL_OUTPUT_DONE_SINCE_VERSION) mx_displays_changed();
}

static void done(void *data, struct wl_output *object) {
  (void)data; (void)object;
  mx_displays_changed();
}

static void scale(void *data, struct wl_output *object, int32_t amount) {
  (void)object;
  MxWlOutput *output = data;
  output->scale = MAX(1, amount);
  for (guint i = 0; i < mx_wl.windows->len; i++) {
    MxWindow *window = g_ptr_array_index(mx_wl.windows, i);
    if (g_ptr_array_find(mx_wl_window(window)->outputs, output, NULL)) mx_wl_rescale(window);
  }
}

static void set_name(MxWlOutput *output, const char *label) {
  g_free(output->label);
  output->label = g_strdup(label);
}

static void output_name(void *data, struct wl_output *object, const char *label) {
  (void)object;
  set_name(data, label);
}

static void description(void *data, struct wl_output *object, const char *label) {
  (void)data; (void)object; (void)label;
}

static const struct wl_output_listener listener = {
  .geometry = geometry, .mode = mode, .done = done, .scale = scale,
  .name = output_name, .description = description,
};

static void logical_position(void *data, struct zxdg_output_v1 *object, int32_t x, int32_t y) {
  (void)object;
  MxWlOutput *output = data;
  output->positioned = true;
  output->logical_x = x;
  output->logical_y = y;
}

static void logical_size(void *data, struct zxdg_output_v1 *object, int32_t width, int32_t height) {
  (void)object;
  MxWlOutput *output = data;
  output->logical_width = width;
  output->logical_height = height;
}

static void logical_done(void *data, struct zxdg_output_v1 *object) {
  (void)data; (void)object;
  mx_displays_changed();
}

static void logical_name(void *data, struct zxdg_output_v1 *object, const char *label) {
  (void)object;
  set_name(data, label);
}

static void logical_description(void *data, struct zxdg_output_v1 *object, const char *label) {
  (void)data; (void)object; (void)label;
}

static const struct zxdg_output_v1_listener logical_listener = {
  .logical_position = logical_position, .logical_size = logical_size, .done = logical_done,
  .name = logical_name, .description = logical_description,
};

static void attach_logical(MxWlOutput *output) {
  if (!mx_wl.output_manager) return;
  output->logical = zxdg_output_manager_v1_get_xdg_output(mx_wl.output_manager, output->object);
  zxdg_output_v1_add_listener(output->logical, &logical_listener, output);
}

void mx_wl_bind_outputs(struct wl_registry *registry, uint32_t name, uint32_t version) {
  mx_wl.output_manager = wl_registry_bind(registry, name, &zxdg_output_manager_v1_interface,
    MIN(version, 3));
  for (guint i = 0; i < mx_wl.outputs->len; i++) attach_logical(mx_wl.outputs->pdata[i]);
}

void mx_wl_add_output(struct wl_registry *registry, uint32_t name, uint32_t version) {
  MxWlOutput *output = g_new0(MxWlOutput, 1);
  output->name = name;
  output->scale = 1;
  output->object = wl_registry_bind(registry, name, &wl_output_interface, MIN(version, 4));
  g_ptr_array_add(mx_wl.outputs, output);
  wl_output_add_listener(output->object, &listener, output);
  attach_logical(output);
}

void mx_wl_output_free(void *data) {
  MxWlOutput *output = data;
  if (output->logical) zxdg_output_v1_destroy(output->logical);
  if (wl_output_get_version(output->object) >= WL_OUTPUT_RELEASE_SINCE_VERSION)
    wl_output_release(output->object);
  else wl_output_destroy(output->object);
  g_free(output->label);
  g_free(output->model);
  g_free(output);
}

void mx_wl_remove_output(uint32_t name) {
  for (guint i = 0; i < mx_wl.outputs->len; i++) {
    MxWlOutput *output = mx_wl.outputs->pdata[i];
    if (output->name != name) continue;
    for (guint j = 0; j < mx_wl.windows->len; j++) {
      MxWindow *w = mx_wl.windows->pdata[j];
      if (!g_ptr_array_remove(mx_wl_window(w)->outputs, output)) continue;
      mx_wl_rescale(w);
      w->event(w->token, MX_GEOMETRY, 0, 0, 0, 0, 0, 0, NULL);
    }
    g_ptr_array_remove_index(mx_wl.outputs, i);
    mx_displays_changed();
    return;
  }
}

void mx_wl_displays(void *context, MxDisplayEmit emit) {
  for (guint i = 0; i < mx_wl.outputs->len; i++) {
    const MxWlOutput *output = mx_wl.outputs->pdata[i];
    bool rotated = (output->transform & 1) != 0;
    float width = rotated ? output->height : output->width;
    float height = rotated ? output->width : output->height;
    float scale = output->scale;
    MxDisplayRect bounds = {output->positioned ? output->logical_x : output->x,
      output->positioned ? output->logical_y : output->y, width / scale, height / scale};
    if (output->logical_width > 0 && output->logical_height > 0) {
      bounds.w = output->logical_width;
      bounds.h = output->logical_height;
      if (width > 0 && height > 0) scale = (width / bounds.w + height / bounds.h) / 2;
    }
    if (bounds.w <= 0 || bounds.h <= 0) continue;
    const char *name = output->label ? output->label : output->model;
    MxDisplay display = {.id = output->name, .name = name ? name : "Wayland output",
      .bounds = bounds, .visible_bounds = bounds, .scale = scale,
      .refresh_hz = output->refresh_millihz / 1000.0};
    emit(context, &display);
  }
}

static MxWlOutput *window_output(MxWindow *window) {
  GPtrArray *outputs = mx_wl_window(window)->outputs;
  return outputs->len ? outputs->pdata[0] : NULL;
}

uint64_t mx_wl_window_display(MxWindow *window) {
  MxWlOutput *output = window_output(window);
  return output ? output->name : 0;
}

double mx_wl_window_hz(MxWindow *window) {
  MxWlOutput *output = window_output(window);
  return output ? output->refresh_millihz / 1000.0 : 0;
}
