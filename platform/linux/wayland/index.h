#ifndef MOXY_UI_WAYLAND_H
#define MOXY_UI_WAYLAND_H

#include "../window.h"

#include <wayland-client.h>
#include <wayland-cursor.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-compose.h>

#include "protocols/activation.h"
#include "protocols/background.h"
#include "protocols/config.h"
#include "protocols/decoration.h"
#include "protocols/foreign.h"
#include "protocols/fractionalscale.h"
#include "protocols/output.h"
#include "protocols/shell.h"
#include "protocols/textinput.h"
#include "protocols/viewporter.h"
#if MOXY_KDE_BLUR
#include "protocols/kdeblur.h"
#endif

enum { MX_WL_LEFT = 1, MX_WL_RIGHT = 2, MX_WL_TOP = 4, MX_WL_BOTTOM = 8 };
enum { MX_WL_MAXIMIZED = 16, MX_WL_FULLSCREEN = 32 };
enum { MX_WL_MENU = 1, MX_WL_MINIMIZE = 2, MX_WL_MAXIMIZE = 4, MX_WL_CAN_FULLSCREEN = 8 };

typedef struct {
  struct wl_surface *surface;
  struct ext_background_effect_surface_v1 *background;
#if MOXY_KDE_BLUR
  struct org_kde_kwin_blur *kde_blur;
#endif
  bool blurred;
  struct xdg_surface *xdg;
  struct xdg_toplevel *toplevel;
  struct zxdg_toplevel_decoration_v1 *decoration;
  struct zxdg_exported_v2 *exported;
  char *portal_parent;
  int prompt;
  struct wp_viewport *viewport;
  struct wp_fractional_scale_v1 *fractional;
  struct wl_callback *mode_frame;
  struct wl_callback *presentation_frame;
  GPtrArray *outputs;
  int width, height, next_width, next_height;
  int normal_width, normal_height, min_width, min_height;
  int mode_after_fullscreen;
  uint32_t layout, pending_layout, capabilities;
  bool client_frame, pending_client, fixed_size;
  int preferred_scale;
  float scale, fractional_scale;
  bool configured, pending_focus, focused, editable, pending_suspended;
  int cursor;
  char *surrounding;
  long anchor, caret;
  int ime_x, ime_y, ime_height;
} MxWlWindow;

typedef struct {
  uint32_t name;
  struct wl_output *object;
  struct zxdg_output_v1 *logical;
  char *label, *model;
  int scale, transform;
  int x, y, width, height, refresh_millihz;
  int logical_x, logical_y, logical_width, logical_height;
  bool positioned;
} MxWlOutput;

typedef struct MxWlOffer MxWlOffer;

typedef struct {
  struct wl_display *display;
  struct wl_registry *registry;
  struct wl_compositor *compositor;
  struct ext_background_effect_manager_v1 *background;
  uint32_t background_name;
  bool background_blur;
#if MOXY_KDE_BLUR
  struct org_kde_kwin_blur_manager *kde_blur;
  uint32_t kde_blur_name;
#endif
  struct xdg_wm_base *shell;
  struct wl_shm *shm;
  struct wl_seat *seat;
  uint32_t seat_name;
  struct zxdg_decoration_manager_v1 *decorations;
  struct zxdg_exporter_v2 *exporter;
  struct wp_viewporter *viewporter;
  struct wp_fractional_scale_manager_v1 *fractional;
  struct xdg_activation_v1 *activation;
  struct zxdg_output_manager_v1 *output_manager;
  GPtrArray *outputs, *windows, *activation_tokens;
  GArray *poll;
  struct wl_pointer *pointer;
  struct wl_keyboard *keyboard;
  MxWindow *pointed, *keyed;
  float pointer_x, pointer_y, wheel_pixels[2], wheel_steps[2];
  bool wheel_discrete[2], dragging, resizing, press;
  uint32_t pointer_serial, input_serial, press_serial, drag_serial;
  struct wl_cursor_theme *cursor_theme;
  struct wl_surface *cursor_surface;
  int applied_cursor;
  struct xkb_context *key_context;
  struct xkb_keymap *keymap;
  struct xkb_state *keys;
  struct xkb_compose_state *compose;
  int32_t repeat_rate, repeat_delay;
  uint32_t repeat_key;
  gint64 repeat_at;
  struct wl_data_device_manager *data_manager;
  struct wl_data_device *data_device;
  struct wl_data_source *source;
  GPtrArray *offers;
  GPtrArray *drops;
  MxWlOffer *selection, *drag;
  char *clipboard, *paste;
  GBytes *clipboard_png;
  bool pending_clipboard;
  MxWindow *drop_window;
  float drop_x, drop_y;
  uint32_t drop_serial;
  struct zwp_text_input_manager_v3 *ime_manager;
  struct zwp_text_input_v3 *text_input;
  MxWindow *ime_window;
  bool ime_enabled, ime_waiting;
  uint32_t ime_serial;
  char *preedit, *commit;
  int32_t preedit_start, preedit_end;
  uint32_t delete_before, delete_after;
} MxWayland;

extern MxWayland mx_wl;

void mx_wl_background_bind(struct wl_registry *, uint32_t, const char *);
void mx_wl_background_remove(uint32_t);
void mx_wl_background_shutdown(void);
void mx_wl_background_destroy(MxWlWindow *);
bool mx_wl_blur_supported(void);
bool mx_wl_set_blur(MxWindow *, bool);

static inline MxWlWindow *mx_wl_window(MxWindow *window) { return window->handle; }

MxWindow *mx_wl_find(struct wl_surface *surface);
bool mx_wl_prepare(void);
void mx_wl_shutdown(void);
void mx_wl_pump(int timeout);
void mx_wl_focus(MxWindow *window, bool focused);
void mx_wl_rescale(MxWindow *window);
void mx_wl_flush(void);
void mx_wl_bind_outputs(struct wl_registry *registry, uint32_t name, uint32_t version);
void mx_wl_add_output(struct wl_registry *registry, uint32_t name, uint32_t version);
void mx_wl_remove_output(uint32_t name);
void mx_wl_output_free(void *data);
void mx_wl_displays(void *context, MxDisplayEmit emit);
uint64_t mx_wl_window_display(MxWindow *window);
double mx_wl_window_hz(MxWindow *window);
void mx_wl_prompt_parent(MxWindow *window, int request);
void mx_wl_input_open(void);
void mx_wl_input_close(void);
void mx_wl_input_forget(MxWindow *window);
void mx_wl_keyboard_capability(bool active);
void mx_wl_keyboard_forget(MxWindow *window);
void mx_wl_keyboard_layout(void);
void mx_wl_pointer_capability(bool active);
void mx_wl_pointer_forget(MxWindow *window);
int mx_wl_modifiers(void);
int mx_wl_repeat_timeout(int timeout);
void mx_wl_repeat(void);
void mx_wl_cursor(MxWindow *window, int cursor);
void mx_wl_update_cursor(MxWindow *window);
int mx_wl_chrome(MxWindow *window, MxChromeInsets *insets);
bool mx_wl_set_mode(MxWindow *window, int mode);
int mx_wl_resize_edge(MxWindow *window, float x, float y);
bool mx_wl_window_action(MxWindow *window, int action);
bool mx_wl_minimize(MxWindow *window, bool request);
void mx_wl_size_limits(MxWlWindow *window);
void mx_wl_input_serial(uint32_t serial);
void mx_wl_data_open(void);
void mx_wl_data_close(void);
void mx_wl_data_forget(MxWindow *window);
bool mx_wl_drag_supported(void);
bool mx_wl_drag_export(MxWindow *window, const char *text, const char *path);
void mx_wl_clipboard_write(const char *text);
const char *mx_wl_clipboard_read(void);
void mx_wl_image_clipboard(int request, const uint8_t *png, size_t length,
                           MxClipboardResult complete);
void mx_wl_ime_open(void);
void mx_wl_ime_close(void);
void mx_wl_ime_forget(MxWindow *window);
void mx_wl_ime_enable(MxWindow *window, int active);
void mx_wl_ime_anchor(MxWindow *window, float x, float y, float height, const char *text,
                      long start, long end);

#endif
