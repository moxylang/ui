#ifndef MOXY_UI_WAYLAND_DATA_H
#define MOXY_UI_WAYLAND_DATA_H

#include "index.h"

#include <poll.h>

struct MxWlOffer {
  struct wl_data_offer *object;
  char *text, *files;
  bool png;
  int text_rank;
  const char *accepted;
  uint32_t action;
};

extern const char mx_wl_plain_utf8[], mx_wl_plain[], mx_wl_uri_list[];

void mx_wl_offer_free(void *data);
int mx_wl_offer_pipe(MxWlOffer *offer, const char *mime);
void mx_wl_send_bytes(int fd, const char *value);

void mx_wl_drop_open(void);
void mx_wl_drop_close(void);
void mx_wl_drop_forget(MxWindow *window);
void mx_wl_drop_enter(void *data, struct wl_data_device *device, uint32_t serial,
                      struct wl_surface *surface, wl_fixed_t x, wl_fixed_t y,
                      struct wl_data_offer *object);
void mx_wl_drop_leave(void *data, struct wl_data_device *device);
void mx_wl_drop_motion(void *data, struct wl_data_device *device, uint32_t time,
                       wl_fixed_t x, wl_fixed_t y);
void mx_wl_drop_take(void *data, struct wl_data_device *device);
int mx_wl_drop_poll(GArray *fds, int timeout);
void mx_wl_drop_ready(const struct pollfd *fds);
void mx_wl_source_close(void);
void mx_wl_source_forget(MxWindow *window);

#endif
