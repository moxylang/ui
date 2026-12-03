#include "index.h"

static void seat_capabilities(void *data, struct wl_seat *seat, uint32_t caps) {
  (void)data;
  (void)seat;
  mx_wl_pointer_capability(caps & WL_SEAT_CAPABILITY_POINTER);
  mx_wl_keyboard_capability(caps & WL_SEAT_CAPABILITY_KEYBOARD);
}

static void seat_name(void *data, struct wl_seat *seat, const char *name) {
  (void)data; (void)seat; (void)name;
}

static const struct wl_seat_listener seat_listener = {
  .capabilities = seat_capabilities, .name = seat_name,
};

void mx_wl_input_open(void) {
  wl_seat_add_listener(mx_wl.seat, &seat_listener, NULL);
  mx_wl_data_open();
  mx_wl_ime_open();
}

void mx_wl_input_forget(MxWindow *window) {
  mx_wl_pointer_forget(window);
  mx_wl_keyboard_forget(window);
}

void mx_wl_input_close(void) {
  mx_wl_ime_close();
  mx_wl_data_close();
  if (!mx_wl.seat) return;
  mx_wl_pointer_capability(false);
  mx_wl_keyboard_capability(false);
  if (wl_seat_get_version(mx_wl.seat) >= WL_SEAT_RELEASE_SINCE_VERSION)
    wl_seat_release(mx_wl.seat);
  else wl_seat_destroy(mx_wl.seat);
  mx_wl.seat = NULL;
  mx_wl.input_serial = 0;
}
