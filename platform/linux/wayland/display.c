#include "data.h"

#include <errno.h>
#include <locale.h>
#include <string.h>

MxWayland mx_wl;

void mx_wl_flush(void) {
  if (wl_display_flush(mx_wl.display) < 0 && errno != EAGAIN) mxp_quit();
}

static void shell_ping(void *data, struct xdg_wm_base *shell, uint32_t serial) {
  (void)data;
  xdg_wm_base_pong(shell, serial);
}

static const struct xdg_wm_base_listener shell_listener = {.ping = shell_ping};

static void registry_global(void *data, struct wl_registry *registry, uint32_t name,
                            const char *interface, uint32_t version) {
  (void)data;
  if (!strcmp(interface, wl_compositor_interface.name) && !mx_wl.compositor && version >= 3) {
    mx_wl.compositor = wl_registry_bind(registry, name, &wl_compositor_interface, MIN(version, 6));
  } else if (!strcmp(interface, xdg_wm_base_interface.name) && !mx_wl.shell) {
    uint32_t supported = 5;
#ifdef XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION
    supported = XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION;
#endif
    mx_wl.shell = wl_registry_bind(registry, name, &xdg_wm_base_interface, MIN(version, supported));
    xdg_wm_base_add_listener(mx_wl.shell, &shell_listener, NULL);
  } else if (!strcmp(interface, wl_shm_interface.name) && !mx_wl.shm) {
    mx_wl.shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
  } else if (!strcmp(interface, wl_seat_interface.name) && !mx_wl.seat) {
    mx_wl.seat_name = name;
    mx_wl.seat = wl_registry_bind(registry, name, &wl_seat_interface, MIN(version, 8));
    mx_wl_input_open();
  } else if (!strcmp(interface, wl_data_device_manager_interface.name) && !mx_wl.data_manager) {
    mx_wl.data_manager = wl_registry_bind(registry, name, &wl_data_device_manager_interface, MIN(version, 3));
    mx_wl_data_open();
  } else if (!strcmp(interface, zwp_text_input_manager_v3_interface.name) && !mx_wl.ime_manager) {
    mx_wl.ime_manager = wl_registry_bind(registry, name, &zwp_text_input_manager_v3_interface, 1);
    mx_wl_ime_open();
  } else if (!strcmp(interface, zxdg_decoration_manager_v1_interface.name) && !mx_wl.decorations) {
    mx_wl.decorations = wl_registry_bind(registry, name, &zxdg_decoration_manager_v1_interface, 1);
  } else if (!strcmp(interface, zxdg_exporter_v2_interface.name) && !mx_wl.exporter) {
    mx_wl.exporter = wl_registry_bind(registry, name, &zxdg_exporter_v2_interface, 1);
  } else if (!strcmp(interface, wp_viewporter_interface.name) && !mx_wl.viewporter) {
    mx_wl.viewporter = wl_registry_bind(registry, name, &wp_viewporter_interface, 1);
  } else if (!strcmp(interface, wp_fractional_scale_manager_v1_interface.name) && !mx_wl.fractional) {
    mx_wl.fractional = wl_registry_bind(registry, name, &wp_fractional_scale_manager_v1_interface, 1);
  } else if (!strcmp(interface, xdg_activation_v1_interface.name) && !mx_wl.activation) {
    mx_wl.activation = wl_registry_bind(registry, name, &xdg_activation_v1_interface, 1);
  } else if (!strcmp(interface, zxdg_output_manager_v1_interface.name) && !mx_wl.output_manager) {
    mx_wl_bind_outputs(registry, name, version);
  } else if (!strcmp(interface, wl_output_interface.name)) {
    mx_wl_add_output(registry, name, version);
  } else mx_wl_background_bind(registry, name, interface);
}

static void registry_remove(void *data, struct wl_registry *registry, uint32_t name) {
  (void)data;
  (void)registry;
  if (mx_wl.seat && mx_wl.seat_name == name) mx_wl_input_close();
  mx_wl_background_remove(name);
  mx_wl_remove_output(name);
}

static const struct wl_registry_listener registry_listener = {
  .global = registry_global, .global_remove = registry_remove,
};

static void destroy_token(void *token) { xdg_activation_token_v1_destroy(token); }

void mx_wl_shutdown(void) {
  mx_wl_input_close();
  if (mx_wl.cursor_theme) wl_cursor_theme_destroy(mx_wl.cursor_theme);
  if (mx_wl.cursor_surface) wl_surface_destroy(mx_wl.cursor_surface);
  if (mx_wl.key_context) xkb_context_unref(mx_wl.key_context);
  g_ptr_array_unref(mx_wl.activation_tokens);
  g_ptr_array_unref(mx_wl.outputs);
  if (mx_wl.output_manager) zxdg_output_manager_v1_destroy(mx_wl.output_manager);
  mx_wl_background_shutdown();
  g_ptr_array_unref(mx_wl.windows);
  g_array_unref(mx_wl.poll);
  if (mx_wl.activation) xdg_activation_v1_destroy(mx_wl.activation);
  if (mx_wl.fractional) wp_fractional_scale_manager_v1_destroy(mx_wl.fractional);
  if (mx_wl.viewporter) wp_viewporter_destroy(mx_wl.viewporter);
  if (mx_wl.decorations) zxdg_decoration_manager_v1_destroy(mx_wl.decorations);
  if (mx_wl.exporter) zxdg_exporter_v2_destroy(mx_wl.exporter);
  if (mx_wl.ime_manager) zwp_text_input_manager_v3_destroy(mx_wl.ime_manager);
  if (mx_wl.data_manager) wl_data_device_manager_destroy(mx_wl.data_manager);
  if (mx_wl.shm) wl_shm_destroy(mx_wl.shm);
  if (mx_wl.shell) xdg_wm_base_destroy(mx_wl.shell);
  if (mx_wl.compositor) wl_compositor_destroy(mx_wl.compositor);
  wl_registry_destroy(mx_wl.registry);
  wl_display_disconnect(mx_wl.display);
  mx_wl = (MxWayland){0};
}

bool mx_wl_prepare(void) {
  mx_wl.display = wl_display_connect(NULL);
  if (!mx_wl.display) return false;
  setlocale(LC_CTYPE, "");
  mx_wl.key_context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
  mx_wl.outputs = g_ptr_array_new_with_free_func(mx_wl_output_free);
  mx_wl.windows = g_ptr_array_new();
  mx_wl.poll = g_array_new(FALSE, FALSE, sizeof(struct pollfd));
  mx_wl.activation_tokens = g_ptr_array_new_with_free_func(destroy_token);
  mx_wl.applied_cursor = -1;
  mx_wl.registry = wl_display_get_registry(mx_wl.display);
  wl_registry_add_listener(mx_wl.registry, &registry_listener, NULL);
  if (wl_display_roundtrip(mx_wl.display) >= 0 && mx_wl.compositor && mx_wl.shell &&
      wl_display_roundtrip(mx_wl.display) >= 0) return true;
  mx_wl_shutdown();
  return false;
}

void mx_wl_pump(int timeout) {
  struct wl_display *display = mx_wl.display;
  while (wl_display_prepare_read(display) != 0) {
    if (wl_display_dispatch_pending(display) < 0) { mxp_quit(); return; }
    timeout = 0;
  }
  struct pollfd fd = {.fd = wl_display_get_fd(display), .events = POLLIN};
  if (wl_display_flush(display) < 0) {
    if (errno == EAGAIN) fd.events |= POLLOUT;
    else { wl_display_cancel_read(display); mxp_quit(); return; }
  }
  g_array_set_size(mx_wl.poll, 0);
  g_array_append_val(mx_wl.poll, fd);
  timeout = mx_wl_drop_poll(mx_wl.poll, timeout);
  struct pollfd work = {.fd = mx_work_fd(), .events = POLLIN};
  g_array_append_val(mx_wl.poll, work);
  struct pollfd *fds = (struct pollfd *)mx_wl.poll->data;
  int ready = mx_desktop_poll(fds, mx_wl.poll->len, mx_wl_repeat_timeout(timeout));
  short events = fds[0].revents;
  if (ready > 0 && (events & POLLIN)) {
    if (wl_display_read_events(display) < 0) { mxp_quit(); return; }
  } else {
    wl_display_cancel_read(display);
  }
  if ((ready < 0 && errno != EINTR) || (events & (POLLERR | POLLHUP | POLLNVAL))) {
    mxp_quit();
    return;
  }
  if (events & POLLOUT) mx_wl_flush();
  if (ready >= 0) mx_wl_drop_ready(fds + 1);
  if (wl_display_dispatch_pending(display) < 0) { mxp_quit(); return; }
  mx_wl_repeat();
}

