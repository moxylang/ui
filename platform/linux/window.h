#ifndef MOXY_UI_LINUX_WINDOW_H
#define MOXY_UI_LINUX_WINDOW_H

#include "backend.h"
#include "../frameclock.h"
#include <poll.h>

typedef struct MxWindow {
  struct MxWindow *next;
  void *handle;
  MxGpuTarget *target;
  MxRenderer *renderer;
  MxFrame draw;
  MxEvent event;
  MxAccessAction access;
  char *title;
  MxFrameClock frame_clock;
  uint64_t handled_key_time;
  uint32_t handled_key;
  int token;
  bool dirty, frame_requested, animated, closing, composing, visible, presented, transparent;
} MxWindow;

typedef struct {
  bool (*prepare)(void);
  void (*shutdown)(void);
  bool (*open)(MxWindow *, MxGpu *, float, float, float, float, const MxWindowPlacement *);
  int (*chrome)(MxWindow *, MxChromeInsets *);
  bool (*window_action)(MxWindow *, int);
  void (*show)(MxWindow *, bool activate);
  bool (*raise)(MxWindow *);
  bool (*window_stack)(void *, MxWindowEmit);
  void (*destroy)(MxWindow *);
  bool (*drawable)(MxWindow *, int *, int *, float *);
  void (*frame_pending)(MxWindow *, bool);
  void (*geometry)(MxWindow *, int *, int *, int *, int *);
  bool (*desktop_geometry)(MxWindow *, MxWindowGeometry *);
  bool (*resize)(MxWindow *, float, float);
  bool (*blur_supported)(void);
  bool (*set_blur)(MxWindow *, bool);
  void (*set_title)(MxWindow *, const char *);
  bool (*minimize)(MxWindow *, bool request);
  int (*mode)(MxWindow *);
  bool (*mode_supported)(MxWindow *, int);
  bool (*set_mode)(MxWindow *, int);
  void (*displays)(void *, MxDisplayEmit);
  uint64_t (*window_display)(MxWindow *);
  double (*window_hz)(MxWindow *);
  float (*input_scale)(MxWindow *);
  void (*keyboard_layout)(void);
  void (*pump)(int timeout);
  void (*cursor)(MxWindow *, int);
  bool (*drag_supported)(void);
  bool (*drag_export)(MxWindow *, const char *, const char *);
  void (*prompt_parent)(MxWindow *, int);
  void (*clipboard_write)(const char *);
  const char *(*clipboard_read)(void);
  void (*image_clipboard)(int, const uint8_t *, size_t, MxClipboardResult);
  void (*ime_enable)(MxWindow *, int);
  void (*ime_anchor)(MxWindow *, float, float, float, const char *, long, long);
} MxHost;

extern const MxHost mx_x11_host;
bool mx_x11_supports_unfocused_windows(void);
bool mx_x11_supports_client_titlebar(void);
bool mx_x11_compositor_active(void);
bool mx_x11_transparent_windows_supported(void);
#if MOXY_WAYLAND
extern const MxHost mx_wayland_host;
#endif

MxWindow *mx_find_window(int token);
void mx_window_set_visible(MxWindow *window, bool visible);
void mx_request_window_close(MxWindow *window);
bool mx_raise_window(MxWindow *window);
void mx_window_geometry(MxWindow *window, int *x, int *y, int *width, int *height);
void mx_displays_changed(void);
void mx_keyboard_layout(const char *name);
int mx_work_fd(void);
int mx_desktop_poll(struct pollfd *sockets, nfds_t count, int timeout);
bool mx_settings_watched(void);
bool mx_power_watched(void);
float mx_window_input_scale(MxWindow *window);
bool mx_drop_uris(MxWindow *window, float x, float y, const char *text);
char *mx_drag_file_uri(const char *path);
char *mx_local_file_uri(const char *path);
bool mx_launch_pending(void);
void mx_prompt_parent(MxWindow *window, int request);
void mx_prompt_ready(int request, const char *parent);
bool mx_prompt_pending(void);
bool mx_idle_sleep_pending(void);
void mx_prompt_shutdown(void);

#endif
