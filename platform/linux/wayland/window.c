#include "index.h"
#include "../access/index.h"

#include <math.h>

MxWindow *mx_wl_find(struct wl_surface *surface) {
  MxWindow *window = surface ? wl_surface_get_user_data(surface) : NULL;
  return window && !window->closing ? window : NULL;
}

void mx_wl_focus(MxWindow *window, bool focused) {
  if (!window || window->closing) return;
  MxWlWindow *w = mx_wl_window(window);
  if (w->focused == focused) return;
  w->focused = focused;
  mx_ax_window_state(window->token, focused, w->configured);
  window->event(window->token, focused ? MX_FOCUS : MX_BLUR, 0, 0, 0, 0, 0,
    focused ? -1 : 0, NULL);
  window->dirty = true;
}

void mx_wl_rescale(MxWindow *window) {
  MxWlWindow *w = mx_wl_window(window);
  int scale = w->preferred_scale;
  if (!scale) {
    for (guint i = 0; i < w->outputs->len; i++) {
      MxWlOutput *monitor = g_ptr_array_index(w->outputs, i);
      scale = MAX(scale, monitor->scale);
    }
  }
  scale = MAX(1, scale);
  float exact = w->fractional_scale > 0 ? w->fractional_scale : scale;
  if (w->scale == exact) return;
  w->scale = exact;
  wl_surface_set_buffer_scale(w->surface, w->viewport ? 1 : scale);
  window->dirty = true;
}

static void surface_enter(void *data, struct wl_surface *surface, struct wl_output *output) {
  (void)surface;
  MxWindow *window = data;
  MxWlWindow *w = mx_wl_window(window);
  MxWlOutput *monitor = output ? wl_output_get_user_data(output) : NULL;
  if (monitor && !g_ptr_array_find(w->outputs, monitor, NULL)) {
    g_ptr_array_add(w->outputs, monitor);
    window->event(window->token, MX_GEOMETRY, 0, 0, 0, 0, 0, 0, NULL);
  }
  mx_wl_rescale(window);
}

static void surface_leave(void *data, struct wl_surface *surface, struct wl_output *output) {
  (void)surface;
  MxWindow *window = data;
  if (output && g_ptr_array_remove_fast(mx_wl_window(window)->outputs, wl_output_get_user_data(output)))
    window->event(window->token, MX_GEOMETRY, 0, 0, 0, 0, 0, 0, NULL);
  mx_wl_rescale(window);
}

static void surface_scale(void *data, struct wl_surface *surface, int32_t scale) {
  (void)surface;
  MxWindow *window = data;
  mx_wl_window(window)->preferred_scale = MAX(1, scale);
  mx_wl_rescale(window);
}

static void surface_transform(void *data, struct wl_surface *surface, uint32_t transform) {
  (void)data; (void)surface; (void)transform;
}

static const struct wl_surface_listener surface_listener = {
  .enter = surface_enter, .leave = surface_leave,
  .preferred_buffer_scale = surface_scale, .preferred_buffer_transform = surface_transform,
};

static void frame_ready(void *data, struct wl_callback *callback, uint32_t time) {
  (void)time;
  MxWindow *window = data;
  if (mx_wl_window(window)->presentation_frame == callback)
    mx_wl_window(window)->presentation_frame = NULL;
  wl_callback_destroy(callback);
}

static const struct wl_callback_listener frame_listener = {.done = frame_ready};

static void frame_pending(MxWindow *window, bool pending) {
  MxWlWindow *w = mx_wl_window(window);
  if (!pending) {
    g_clear_pointer(&w->presentation_frame, wl_callback_destroy);
  } else if (!w->presentation_frame) {
    // request the callback on the same surface commit as the GPU present
    w->presentation_frame = wl_surface_frame(w->surface);
    if (w->presentation_frame &&
        wl_callback_add_listener(w->presentation_frame, &frame_listener, window) < 0)
      g_clear_pointer(&w->presentation_frame, wl_callback_destroy);
  }
}

static void fractional_scale(void *data, struct wp_fractional_scale_v1 *surface, uint32_t scale) {
  (void)surface;
  MxWindow *window = data;
  if (!scale) return;
  mx_wl_window(window)->fractional_scale = scale / 120.0f;
  mx_wl_rescale(window);
}

static const struct wp_fractional_scale_v1_listener fractional_listener = {
  .preferred_scale = fractional_scale,
};

static void decoration_configure(void *data, struct zxdg_toplevel_decoration_v1 *object, uint32_t mode) {
  (void)object;
  MxWindow *window = data;
  mx_wl_window(window)->pending_client = mode != ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
}

static const struct zxdg_toplevel_decoration_v1_listener decoration_listener = {
  .configure = decoration_configure,
};

static int window_mode(MxWindow *window) {
  uint32_t layout = mx_wl_window(window)->layout;
  if (layout & MX_WL_FULLSCREEN) return MX_FULLSCREEN;
  return layout & MX_WL_MAXIMIZED ? MX_MAXIMIZED : MX_WINDOWED;
}

static bool mode_supported(MxWindow *window, int mode) {
  uint32_t caps = mx_wl_window(window)->capabilities;
  if (mode == MX_WINDOWED) return true;
  if (mode == MX_MAXIMIZED) return (caps & MX_WL_MAXIMIZE) != 0;
  return mode == MX_FULLSCREEN && (caps & MX_WL_CAN_FULLSCREEN) != 0;
}

static void request_windowed_mode(MxWlWindow *window, int mode) {
  if (mode == MX_MAXIMIZED) xdg_toplevel_set_maximized(window->toplevel);
  else xdg_toplevel_unset_maximized(window->toplevel);
}

static void mode_frame_done(void *data, struct wl_callback *callback, uint32_t time) {
  (void)time;
  MxWindow *window = data;
  MxWlWindow *native = mx_wl_window(window);
  wl_callback_destroy(callback);
  native->mode_frame = NULL;
  int mode = native->mode_after_fullscreen;
  native->mode_after_fullscreen = -1;
  if (window->closing || mode < 0 || window_mode(window) == MX_FULLSCREEN) return;
  request_windowed_mode(native, mode);
  mx_wl_flush();
}

static const struct wl_callback_listener mode_frame_listener = {.done = mode_frame_done};

bool mx_wl_set_mode(MxWindow *window, int mode) {
  if (!mode_supported(window, mode)) return false;
  MxWlWindow *native = mx_wl_window(window);
  g_clear_pointer(&native->mode_frame, wl_callback_destroy);
  native->mode_after_fullscreen = -1;
  if (mode == MX_FULLSCREEN) {
    xdg_toplevel_set_fullscreen(native->toplevel, NULL);
  } else {
    xdg_toplevel_unset_fullscreen(native->toplevel);
    if (window_mode(window) == MX_FULLSCREEN) native->mode_after_fullscreen = mode;
    else request_windowed_mode(native, mode);
  }
  mx_wl_flush();
  return true;
}

static void surface_size(MxWlWindow *w) {
  if (w->viewport) wp_viewport_set_destination(w->viewport, w->width, w->height);
  xdg_surface_set_window_geometry(w->xdg, 0, 0, w->width, w->height);
}

static void surface_configure(void *data, struct xdg_surface *surface, uint32_t serial) {
  MxWindow *window = data;
  MxWlWindow *w = mx_wl_window(window);
  xdg_surface_ack_configure(surface, serial);
  int previous_mode = window_mode(window);
  int previous_width = w->width, previous_height = w->height;
  bool previously_constrained = w->layout != 0;
  bool decoration_changed = w->client_frame != w->pending_client;
  w->client_frame = w->pending_client;
  w->layout = w->pending_layout;
  MxChromeInsets insets;
  mx_wl_chrome(window, &insets);
  int horizontal = insets.left + insets.right;
  int vertical = insets.top + insets.bottom;
  bool constrained = w->layout != 0;
  bool accept_configure_size = constrained || !w->fixed_size;
  int preferred_width = constrained && w->configured ? w->width : w->normal_width + horizontal;
  int preferred_height = constrained && w->configured ? w->height : w->normal_height + vertical;
  w->width = accept_configure_size && w->next_width > 0 ? w->next_width : MIN(32767, preferred_width);
  w->height = accept_configure_size && w->next_height > 0 ? w->next_height : MIN(32767, preferred_height);
  w->next_width = w->next_height = 0;
  if (!constrained) {
    w->normal_width = MAX(1, w->width - horizontal);
    w->normal_height = MAX(1, w->height - vertical);
  }
  if (decoration_changed || (w->fixed_size && constrained != previously_constrained))
    mx_wl_size_limits(w);
  if (mx_wl.pointed == window) mx_wl_update_cursor(window);
  if (!w->configured) mx_ax_window_state(window->token, w->focused, true);
  w->configured = true;
  if (!mx_wl.keyboard) mx_wl_focus(window, w->pending_focus);
  surface_size(w);
  window->dirty = true;
  int mode = window_mode(window);
  if (mode != previous_mode || w->width != previous_width || w->height != previous_height ||
      w->pending_suspended) frame_pending(window, false);
  if (mode != MX_FULLSCREEN && w->mode_after_fullscreen >= 0 && !w->mode_frame) {
    // some compositors keep fullscreen until the first post-fullscreen surface commit
    w->mode_frame = wl_surface_frame(w->surface);
    wl_callback_add_listener(w->mode_frame, &mode_frame_listener, window);
  }
  if (window->event)
    window->event(window->token, MX_GEOMETRY, 0, 0, 0, 0, 0, 0, NULL);
  mx_window_set_visible(window, !w->pending_suspended);
}

static bool resize(MxWindow *window, float width, float height) {
  MxWlWindow *w = mx_wl_window(window);
  if (w->layout != 0) return false;
  MxChromeInsets insets;
  mx_wl_chrome(window, &insets);
  int horizontal = insets.left + insets.right, vertical = insets.top + insets.bottom;
  int wide = lroundf(CLAMP(width, 1, 32767 - horizontal));
  int high = lroundf(CLAMP(height, 1, 32767 - vertical));
  if (w->normal_width == wide && w->normal_height == high) return true;
  w->normal_width = wide;
  w->normal_height = high;
  w->width = wide + horizontal;
  w->height = high + vertical;
  if (w->fixed_size) mx_wl_size_limits(w);
  if (w->configured) {
    surface_size(w);
    frame_pending(window, false);
  }
  window->event(window->token, MX_GEOMETRY, 0, 0, 0, 0, 0, 0, NULL);
  return true;
}

static const struct xdg_surface_listener configure_listener = {.configure = surface_configure};

static void toplevel_configure(void *data, struct xdg_toplevel *top, int32_t width, int32_t height,
                               struct wl_array *states) {
  (void)top;
  MxWindow *window = data;
  MxWlWindow *w = mx_wl_window(window);
  w->next_width = width;
  w->next_height = height;
  w->pending_focus = false;
  w->pending_suspended = false;
  w->pending_layout = 0;
  uint32_t *state;
  wl_array_for_each(state, states) {
    switch (*state) {
      case XDG_TOPLEVEL_STATE_ACTIVATED: w->pending_focus = true; break;
      case XDG_TOPLEVEL_STATE_MAXIMIZED: w->pending_layout |= MX_WL_MAXIMIZED; break;
      case XDG_TOPLEVEL_STATE_FULLSCREEN: w->pending_layout |= MX_WL_FULLSCREEN; break;
      case XDG_TOPLEVEL_STATE_TILED_LEFT: w->pending_layout |= MX_WL_LEFT; break;
      case XDG_TOPLEVEL_STATE_TILED_RIGHT: w->pending_layout |= MX_WL_RIGHT; break;
      case XDG_TOPLEVEL_STATE_TILED_TOP: w->pending_layout |= MX_WL_TOP; break;
      case XDG_TOPLEVEL_STATE_TILED_BOTTOM: w->pending_layout |= MX_WL_BOTTOM; break;
#ifdef XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION
      case XDG_TOPLEVEL_STATE_SUSPENDED: w->pending_suspended = true; break;
#endif
    }
  }
}

static void toplevel_close(void *data, struct xdg_toplevel *top) {
  (void)top;
  mx_request_window_close(data);
}

static void configure_bounds(void *data, struct xdg_toplevel *top, int32_t width, int32_t height) {
  (void)data; (void)top; (void)width; (void)height;
}

static void capabilities(void *data, struct xdg_toplevel *top, struct wl_array *values) {
  (void)top;
  MxWindow *window = data;
  MxWlWindow *w = mx_wl_window(window);
  uint32_t previous = w->capabilities;
  w->capabilities = 0;
  uint32_t *value;
  wl_array_for_each(value, values) {
    if (*value == XDG_TOPLEVEL_WM_CAPABILITIES_WINDOW_MENU) w->capabilities |= MX_WL_MENU;
    if (*value == XDG_TOPLEVEL_WM_CAPABILITIES_MINIMIZE) w->capabilities |= MX_WL_MINIMIZE;
    if (*value == XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE) w->capabilities |= MX_WL_MAXIMIZE;
    if (*value == XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN)
      w->capabilities |= MX_WL_CAN_FULLSCREEN;
  }
  if (w->capabilities != previous && window->event)
    window->event(window->token, MX_GEOMETRY, 0, 0, 0, 0, 0, 0, NULL);
  window->dirty = true;
}

static const struct xdg_toplevel_listener toplevel_listener = {
  .configure = toplevel_configure, .close = toplevel_close, .configure_bounds = configure_bounds,
  .wm_capabilities = capabilities,
};

static void destroy(MxWindow *window) {
  MxWlWindow *w = mx_wl_window(window);
  mx_wl_input_forget(window);
  mx_wl_data_forget(window);
  mx_wl_ime_forget(window);
  g_ptr_array_remove_fast(mx_wl.windows, window);
  if (w->decoration) zxdg_toplevel_decoration_v1_destroy(w->decoration);
  if (w->exported) zxdg_exported_v2_destroy(w->exported);
  g_free(w->portal_parent);
  if (w->fractional) wp_fractional_scale_v1_destroy(w->fractional);
  if (w->viewport) wp_viewport_destroy(w->viewport);
  mx_wl_background_destroy(w);
  g_clear_pointer(&w->mode_frame, wl_callback_destroy);
  frame_pending(window, false);
  xdg_toplevel_destroy(w->toplevel);
  xdg_surface_destroy(w->xdg);
  wl_surface_destroy(w->surface);
  g_ptr_array_unref(w->outputs);
  g_free(w->surrounding);
  g_free(w);
}

static void set_title(MxWindow *window, const char *title) {
  xdg_toplevel_set_title(mx_wl_window(window)->toplevel, title);
}

static bool open_window(MxWindow *window, MxGpu *device, float width, float height,
                        float min_width, float min_height, const MxWindowPlacement *placement) {
  MxWlWindow *w = g_new0(MxWlWindow, 1);
  window->handle = w;
  w->scale = 1;
  w->width = w->normal_width = (int)CLAMP(width, 1, 32767);
  w->height = w->normal_height = (int)CLAMP(height, 1, 32767);
  w->min_width = (int)CLAMP(min_width, 0, 32767);
  w->min_height = (int)CLAMP(min_height, 0, 32767);
  w->mode_after_fullscreen = -1;
  w->fixed_size = placement && placement->fixed_size;
  bool client_titlebar = placement && placement->client_titlebar;
  w->client_frame = w->pending_client = client_titlebar || mx_wl.decorations == NULL;
  w->capabilities = MX_WL_MENU | MX_WL_MINIMIZE | MX_WL_MAXIMIZE | MX_WL_CAN_FULLSCREEN;
  w->outputs = g_ptr_array_new();
  w->surface = wl_compositor_create_surface(mx_wl.compositor);
  wl_surface_add_listener(w->surface, &surface_listener, window);
  w->xdg = xdg_wm_base_get_xdg_surface(mx_wl.shell, w->surface);
  xdg_surface_add_listener(w->xdg, &configure_listener, window);
  w->toplevel = xdg_surface_get_toplevel(w->xdg);
  xdg_toplevel_add_listener(w->toplevel, &toplevel_listener, window);
  xdg_toplevel_set_app_id(w->toplevel, "moxy");
  set_title(window, window->title);
  if (placement && placement->mode != MX_WINDOWED && mode_supported(window, placement->mode)) {
    struct wl_output *target = NULL;
    if (placement->mode == MX_FULLSCREEN && placement->display_id) {
      for (guint i = 0; i < mx_wl.outputs->len; i++) {
        MxWlOutput *output = mx_wl.outputs->pdata[i];
        if (output->name == placement->display_id) { target = output->object; break; }
      }
    }
    if (placement->mode == MX_FULLSCREEN) xdg_toplevel_set_fullscreen(w->toplevel, target);
    else request_windowed_mode(w, placement->mode);
  }
  mx_wl_size_limits(w);
  if (mx_wl.decorations) {
    w->decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(mx_wl.decorations, w->toplevel);
    zxdg_toplevel_decoration_v1_add_listener(w->decoration, &decoration_listener, window);
    zxdg_toplevel_decoration_v1_set_mode(w->decoration, client_titlebar
      ? ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE : ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
  }
  if (mx_wl.viewporter && mx_wl.fractional) {
    w->viewport = wp_viewporter_get_viewport(mx_wl.viewporter, w->surface);
    w->fractional = wp_fractional_scale_manager_v1_get_fractional_scale(mx_wl.fractional, w->surface);
    wp_fractional_scale_v1_add_listener(w->fractional, &fractional_listener, window);
  }
  window->target = mxg_surface(device, mx_wl.display, w->surface, 0, 0, 0);
  if (!window->target) {
    destroy(window);
    return false;
  }
  g_ptr_array_add(mx_wl.windows, window);
  return true;
}

static void show(MxWindow *window, bool activate) {
  // ordinary xdg-toplevel mapping leaves the focus decision to the compositor
  (void)activate;
  wl_surface_commit(mx_wl_window(window)->surface);
  mx_wl_flush();
}

static void activation_done(void *data, struct xdg_activation_token_v1 *token, const char *value) {
  MxWindow *window = mx_find_window(GPOINTER_TO_INT(data));
  if (window) xdg_activation_v1_activate(mx_wl.activation, value, mx_wl_window(window)->surface);
  g_ptr_array_remove_fast(mx_wl.activation_tokens, token);
}

static const struct xdg_activation_token_v1_listener activation_listener = {.done = activation_done};

static bool raise_window(MxWindow *window) {
  if (!mx_wl.activation) return mx_wl_window(window)->focused;
  struct xdg_activation_token_v1 *token = xdg_activation_v1_get_activation_token(mx_wl.activation);
  g_ptr_array_add(mx_wl.activation_tokens, token);
  xdg_activation_token_v1_add_listener(token, &activation_listener, GINT_TO_POINTER(window->token));
  if (mx_wl.seat && mx_wl.input_serial)
    xdg_activation_token_v1_set_serial(token, mx_wl.input_serial, mx_wl.seat);
  if (mx_wl.keyed)
    xdg_activation_token_v1_set_surface(token, mx_wl_window(mx_wl.keyed)->surface);
  xdg_activation_token_v1_set_app_id(token, "moxy");
  xdg_activation_token_v1_commit(token);
  mx_wl_flush();
  return true;
}

static bool drawable(MxWindow *window, int *width, int *height, float *scale) {
  MxWlWindow *w = mx_wl_window(window);
  *width = (int)roundf(w->width * w->scale);
  *height = (int)roundf(w->height * w->scale);
  *scale = w->scale;
  return w->configured && !w->presentation_frame;
}

static void geometry(MxWindow *window, int *x, int *y, int *width, int *height) {
  MxWlWindow *w = mx_wl_window(window);
  if (x) *x = 0;
  if (y) *y = 0;
  if (width) *width = w->width;
  if (height) *height = w->height;
}

static bool desktop_geometry(MxWindow *window, MxWindowGeometry *result) {
  MxWlWindow *w = mx_wl_window(window);
  MxChromeInsets insets;
  mx_wl_chrome(window, &insets);
  if (!w->configured) {
    *result = (MxWindowGeometry){.frame = {0, 0, w->normal_width + insets.left + insets.right,
      w->normal_height + insets.top + insets.bottom},
      .content_width = w->normal_width, .content_height = w->normal_height};
    return true;
  }
  *result = (MxWindowGeometry){.frame = {0, 0, w->width, w->height},
    .content_width = MAX(0, w->width - insets.left - insets.right),
    .content_height = MAX(0, w->height - insets.top - insets.bottom)};
  return true;
}

static float input_scale(MxWindow *window) { (void)window; return 1; }

const MxHost mx_wayland_host = {
  .prepare = mx_wl_prepare, .shutdown = mx_wl_shutdown,
  .keyboard_layout = mx_wl_keyboard_layout,
  .open = open_window, .chrome = mx_wl_chrome, .window_action = mx_wl_window_action, .show = show, .raise = raise_window, .destroy = destroy,
  .drawable = drawable, .frame_pending = frame_pending, .geometry = geometry,
  .input_scale = input_scale, .pump = mx_wl_pump,
  .desktop_geometry = desktop_geometry, .resize = resize, .set_title = set_title,
  .blur_supported = mx_wl_blur_supported, .set_blur = mx_wl_set_blur,
  .minimize = mx_wl_minimize,
  .mode = window_mode, .mode_supported = mode_supported, .set_mode = mx_wl_set_mode,
  .displays = mx_wl_displays, .window_display = mx_wl_window_display, .window_hz = mx_wl_window_hz,
  .drag_supported = mx_wl_drag_supported, .drag_export = mx_wl_drag_export,
  .prompt_parent = mx_wl_prompt_parent,
  .cursor = mx_wl_cursor, .clipboard_write = mx_wl_clipboard_write,
  .clipboard_read = mx_wl_clipboard_read,
  .image_clipboard = mx_wl_image_clipboard,
  .ime_enable = mx_wl_ime_enable, .ime_anchor = mx_wl_ime_anchor,
};
