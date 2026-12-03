#include "index.h"
#include "../cursor.h"

#include <linux/input-event-codes.h>

static void pointer_event(int kind, float dx, float dy, int button) {
  MxWindow *w = mx_wl.pointed;
  if (w && !w->closing)
    w->event(w->token, kind, mx_wl.pointer_x, mx_wl.pointer_y, dx, dy, button, mx_wl_modifiers(), NULL);
}

void mx_wl_update_cursor(MxWindow *window) {
  if (!mx_wl.pointer || mx_wl.pointed != window) return;
  static const int edges[] = {
    [XDG_TOPLEVEL_RESIZE_EDGE_TOP] = MX_CURSOR_N,
    [XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM] = MX_CURSOR_S,
    [XDG_TOPLEVEL_RESIZE_EDGE_LEFT] = MX_CURSOR_W,
    [XDG_TOPLEVEL_RESIZE_EDGE_RIGHT] = MX_CURSOR_E,
    [XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT] = MX_CURSOR_NWSE,
    [XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT] = MX_CURSOR_NESW,
    [XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT] = MX_CURSOR_NESW,
    [XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT] = MX_CURSOR_NWSE,
  };
  int edge = mx_wl.dragging ? 0 : mx_wl_resize_edge(window, mx_wl.pointer_x, mx_wl.pointer_y);
  int cursor = mx_wl_window(window)->cursor;
  int desired = edge && cursor != MX_CURSOR_HIDDEN ? edges[edge] : cursor;
  if (mx_wl.applied_cursor == desired) return;
  if (desired == MX_CURSOR_HIDDEN) {
    wl_pointer_set_cursor(mx_wl.pointer, mx_wl.pointer_serial, NULL, 0, 0);
    mx_wl.applied_cursor = desired;
    return;
  }
  if (!mx_wl.cursor_theme) return;
  struct wl_cursor *theme = wl_cursor_theme_get_cursor(mx_wl.cursor_theme, mx_cursor_names[desired]);
  if (!theme) theme = wl_cursor_theme_get_cursor(mx_wl.cursor_theme, mx_cursor_legacy[desired]);
  if (!theme) theme = wl_cursor_theme_get_cursor(mx_wl.cursor_theme, "left_ptr");
  if (!theme || !theme->image_count) return;
  struct wl_cursor_image *image = theme->images[0];
  struct wl_buffer *buffer = wl_cursor_image_get_buffer(image);
  if (!buffer) return;
  wl_pointer_set_cursor(mx_wl.pointer, mx_wl.pointer_serial, mx_wl.cursor_surface,
    image->hotspot_x, image->hotspot_y);
  wl_surface_attach(mx_wl.cursor_surface, buffer, 0, 0);
  wl_surface_damage(mx_wl.cursor_surface, 0, 0, image->width, image->height);
  wl_surface_commit(mx_wl.cursor_surface);
  mx_wl.applied_cursor = desired;
}

void mx_wl_cursor(MxWindow *window, int cursor) {
  if (cursor < 0 || cursor >= MX_CURSOR_COUNT) return;
  mx_wl_window(window)->cursor = cursor;
  mx_wl_update_cursor(window);
}

static void pointer_enter(void *data, struct wl_pointer *pointer, uint32_t serial,
                           struct wl_surface *surface, wl_fixed_t x, wl_fixed_t y) {
  (void)data; (void)pointer;
  mx_wl.pointed = mx_wl_find(surface);
  mx_wl.pointer_serial = serial;
  mx_wl.pointer_x = wl_fixed_to_double(x);
  mx_wl.pointer_y = wl_fixed_to_double(y);
  mx_wl.applied_cursor = -1;
  if (!mx_wl.cursor_theme && mx_wl.shm && mx_wl.compositor) {
    const char *size = g_getenv("XCURSOR_SIZE");
    int pixels = size ? (int)CLAMP(g_ascii_strtoll(size, NULL, 10), 1, 256) : 24;
    mx_wl.cursor_theme = wl_cursor_theme_load(g_getenv("XCURSOR_THEME"), pixels, mx_wl.shm);
    if (mx_wl.cursor_theme) mx_wl.cursor_surface = wl_compositor_create_surface(mx_wl.compositor);
  }
  if (mx_wl.pointed) mx_wl_update_cursor(mx_wl.pointed);
  pointer_event(MX_MOVE, 0, 0, 0);
}

static void clear_pointer(void) {
  pointer_event(MX_LEAVE, 0, 0, 0);
  mx_wl.pointed = NULL;
  mx_wl.dragging = mx_wl.resizing = false;
  mx_wl.drag_serial = 0;
  mx_wl.applied_cursor = -1;
}

static void pointer_leave(void *data, struct wl_pointer *pointer, uint32_t serial, struct wl_surface *surface) {
  (void)data; (void)pointer; (void)serial; (void)surface;
  clear_pointer();
}

static void pointer_motion(void *data, struct wl_pointer *pointer, uint32_t time, wl_fixed_t x, wl_fixed_t y) {
  (void)data; (void)pointer; (void)time;
  float dx = wl_fixed_to_double(x) - mx_wl.pointer_x;
  float dy = wl_fixed_to_double(y) - mx_wl.pointer_y;
  mx_wl.pointer_x += dx;
  mx_wl.pointer_y += dy;
  if (mx_wl.pointed) mx_wl_update_cursor(mx_wl.pointed);
  if (mx_wl.resizing) return;
  pointer_event(MX_MOVE, dx, dy, mx_wl.dragging ? 1 : 0);
}

static void pointer_button(void *data, struct wl_pointer *pointer, uint32_t serial,
                            uint32_t time, uint32_t button, uint32_t state) {
  (void)data; (void)pointer; (void)time;
  mx_wl_input_serial(serial);
  MxWindow *window = mx_wl.pointed;
  if (!window || window->closing) return;
  int code = button == BTN_LEFT ? 1 : button == BTN_RIGHT ? 2 : 3;
  bool pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;
  if (code == 1) {
    if (!pressed && mx_wl.resizing) {
      mx_wl.resizing = false;
      return;
    }
    int edge = mx_wl_resize_edge(window, mx_wl.pointer_x, mx_wl.pointer_y);
    if (pressed && edge) {
      mx_wl.resizing = true;
      xdg_toplevel_resize(mx_wl_window(window)->toplevel, mx_wl.seat, serial, edge);
      return;
    }
    mx_wl.dragging = pressed;
    mx_wl.drag_serial = pressed ? serial : 0;
  }
  mx_wl.press_serial = serial;
  mx_wl.press = pressed;
  pointer_event(pressed ? MX_DOWN : MX_UP, 0, 0, code);
  mx_wl.press = false;
}

static void pointer_frame(void *data, struct wl_pointer *pointer) {
  (void)data; (void)pointer;
  float delta[2];
  for (int axis = 0; axis < 2; axis++) {
    delta[axis] = mx_wl.wheel_discrete[axis] ? mx_wl.wheel_steps[axis] : mx_wl.wheel_pixels[axis];
    mx_wl.wheel_discrete[axis] = false;
    mx_wl.wheel_steps[axis] = mx_wl.wheel_pixels[axis] = 0;
  }
  if (delta[0] || delta[1]) pointer_event(MX_SCROLL, -delta[1], -delta[0], 0);
}

static void pointer_axis(void *data, struct wl_pointer *pointer, uint32_t time, uint32_t axis, wl_fixed_t value) {
  (void)time;
  if (axis > 1) return;
  mx_wl.wheel_pixels[axis] += wl_fixed_to_double(value);
  if (wl_pointer_get_version(pointer) < WL_POINTER_FRAME_SINCE_VERSION) pointer_frame(data, pointer);
}

static void pointer_discrete(void *data, struct wl_pointer *pointer, uint32_t axis, int32_t steps) {
  (void)data; (void)pointer;
  if (axis > 1) return;
  mx_wl.wheel_steps[axis] += steps * 40.0f;
  mx_wl.wheel_discrete[axis] = true;
}

static void pointer_precise(void *data, struct wl_pointer *pointer, uint32_t axis, int32_t steps) {
  (void)data; (void)pointer;
  if (axis > 1) return;
  mx_wl.wheel_steps[axis] += steps / 3.0f;
  mx_wl.wheel_discrete[axis] = true;
}

static void axis_source(void *data, struct wl_pointer *pointer, uint32_t source) {
  (void)data; (void)pointer; (void)source;
}

static void axis_stop(void *data, struct wl_pointer *pointer, uint32_t time, uint32_t axis) {
  (void)data; (void)pointer; (void)time; (void)axis;
}

static const struct wl_pointer_listener pointer_listener = {
  .enter = pointer_enter, .leave = pointer_leave, .motion = pointer_motion, .button = pointer_button,
  .axis = pointer_axis, .frame = pointer_frame, .axis_discrete = pointer_discrete,
  .axis_source = axis_source, .axis_stop = axis_stop, .axis_value120 = pointer_precise,
};

static void close_pointer(void) {
  if (!mx_wl.pointer) return;
  clear_pointer();
  if (wl_pointer_get_version(mx_wl.pointer) >= WL_POINTER_RELEASE_SINCE_VERSION)
    wl_pointer_release(mx_wl.pointer);
  else wl_pointer_destroy(mx_wl.pointer);
  mx_wl.pointer = NULL;
}

void mx_wl_pointer_capability(bool active) {
  if (!active) close_pointer();
  else if (!mx_wl.pointer) {
    mx_wl.pointer = wl_seat_get_pointer(mx_wl.seat);
    wl_pointer_add_listener(mx_wl.pointer, &pointer_listener, NULL);
  }
}

void mx_wl_pointer_forget(MxWindow *window) {
  if (mx_wl.pointed == window) clear_pointer();
}
