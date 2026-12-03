#include "../platform.h"
#include "frame.h"
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define HOST(function) __attribute__((import_module("moxy_web"), import_name(#function)))
#define EXPORT(function) __attribute__((export_name(#function)))

HOST(now) double host_now(void);
HOST(redraw) void host_redraw(void);
HOST(quit) void host_quit(void);
HOST(title) void host_title(const char *title);
HOST(background) void host_background(int opaque, int blurred);
HOST(blur_supported) int host_blur_supported(void);
HOST(show) void host_show(void);
HOST(cursor) void host_cursor(int cursor);
HOST(timer) void host_timer(int token, double seconds);
HOST(clipboard) void host_clipboard(const char *text);
HOST(clipboard_image) void host_clipboard_image(int request, const uint8_t *bytes, size_t length);
HOST(ime) void host_ime(int active);
HOST(ime_anchor) void host_ime_anchor(float x, float y, float height, const char *text, long start, long end);
HOST(primary) int host_primary(void);
HOST(open_url) int host_open_url(const char *url);
HOST(paths_start) void host_paths_start(int request, int multiple);
HOST(paths_cancel) void host_paths_cancel(int request);
HOST(display) void host_display(float *out);
HOST(wake) void host_wake(void);
HOST(access_begin) void host_access_begin(void);
HOST(access_add) void host_access_add(const char *id, const char *parent, int role, const char *label,
  const char *value, float x, float y, float w, float h, int focused, int focusable, int disabled);
HOST(access_end) void host_access_end(void);

extern int mxw_start_app(int reduced_motion);
extern void mxw_stop_app(void);
extern void mxw_reduce_motion(int reduced_motion);
extern void mxw_clear_assets(void);

typedef struct {
  int token;
  float width, height;
  bool presented, visible, animated;
  MxFrame draw;
  MxEvent event;
  MxAccessAction access;
} BrowserWindow;

typedef struct Timer {
  struct Timer *next;
  int token;
  void (*run)(int);
} Timer;

static BrowserWindow window;
static bool page_visible, canvas_focused;
static int path_prompt;
static int appearance;
static void (*appearance_changed)(void);
static MxPathResult path_result;
static Timer *timers;
static char *clipboard;
static int clipboard_image_request;
static MxClipboardResult clipboard_image_result;
static bool clipboard_writing;
static double epoch;
static void (*work_ready)(void);
static void (*display_changed)(void);

const char *mxp_backend(void) { return "WebGPU"; }
int mxp_primary_modifier(void) { return host_primary(); }
int mxp_default_text_rendering(void) { return MX_TEXT_GRAYSCALE; }
int mxp_subpixel_text_supported(int token) {
  return token && token == window.token && mxw_subpixel_available();
}
int mxp_open_url(const char *url) { return host_open_url(url); }

int mxp_prompt_paths(int token, int request, int flags, const char *title,
  const char *directory, const char *name, MxPathResult result) {
  (void)title; (void)directory; (void)name;
  if (!token || token != window.token || !result || path_prompt ||
      (flags & ~MX_PATH_MULTIPLE) != MX_PATH_FILES) return 0;
  path_prompt = request;
  path_result = result;
  host_paths_start(request, (flags & MX_PATH_MULTIPLE) != 0);
  return 1;
}

void mxp_cancel_path_prompt(int request) {
  if (!path_result || request != path_prompt) return;
  path_prompt = 0;
  path_result = NULL;
  host_paths_cancel(request);
}

EXPORT(path_pending) int mxw_path_pending(int request) { return path_result && request == path_prompt; }

EXPORT(path_result) void mxw_path_result(int request, int status, const char *value) {
  if (!mxw_path_pending(request)) return;
  MxPathResult receive = path_result;
  if (status != MX_PATH_ITEM) {
    path_prompt = 0;
    path_result = NULL;
  }
  receive(request, status, value);
}
void mxp_prepare(void) {
  epoch = host_now();
  page_visible = true;
  canvas_focused = false;
}
double mxp_now(void) { return host_now() - epoch; }
int mxp_run_loop(int manual_lifetime) { return manual_lifetime || window.token ? MX_LOOP_HOSTED : MX_LOOP_FAILED; }
void mxp_run(void) { (void)mxp_run_loop(0); }
void mxp_quit(void) { host_quit(); }
int mxp_watch_work(void (*ready)(void)) {
  work_ready = ready;
  return ready != NULL;
}
void mxp_wake(void) { host_wake(); }

void mxp_displays(void *context, MxDisplayEmit emit) {
  float values[9] = {0};
  host_display(values);
  const MxDisplay display = { .id = 1, .name = "Browser display",
    .bounds = {values[0], values[1], values[2], values[3]},
    .visible_bounds = {values[4], values[5], values[6], values[7]},
    .scale = values[8], .primary = 1,
  };
  if (emit) emit(context, &display);
}
uint64_t mxp_window_display(int token) { return token && window.token == token ? 1 : 0; }
int mxp_window_stack(void *context, MxWindowEmit emit) {
  if (!emit) return 0;
  if (window.token && window.visible) emit(context, window.token);
  return 1;
}
void mxp_watch_displays(void (*changed)(void)) { display_changed = changed; }
void mxp_watch_keyboard_layout(MxKeyboardLayout receive) { if (receive) receive(NULL, NULL); }
int mxp_appearance(void) { return appearance; }
void mxp_watch_appearance(void (*changed)(void)) { appearance_changed = changed; }
void mxp_set_appearance(int value) { (void)value; }
int mxp_power_mode(void) { return MX_POWER_UNKNOWN; }
void mxp_watch_power(void (*changed)(void)) { (void)changed; }
void mxp_watch_system_sleep(void (*receive)(int)) { (void)receive; }
void mxp_inhibit_idle_sleep(int request, const char *reason, MxIdleSleepResult complete) {
  (void)reason;
  complete(request, NULL, "System sleep requests are unavailable in this browser.");
}
void mxp_cancel_idle_sleep(int request) { (void)request; }
void mxp_release_idle_sleep(void *handle) { (void)handle; }
int mxp_idle_sleep_active(void *handle) { (void)handle; return 0; }

void mxp_shutdown(void) {
  mxp_cancel_path_prompt(path_prompt);
  mxp_cancel_image_clipboard(clipboard_image_request);
  while (timers) {
    Timer *timer = timers;
    timers = timer->next;
    free(timer);
  }
  free(clipboard);
  clipboard = NULL;
  work_ready = NULL;
  display_changed = NULL;
  mxw_clear_assets();
  mxw_frame_destroy();
}

static void sync_visibility(void) {
  bool visible = window.presented && page_visible;
  if (!window.token || window.visible == visible) return;
  window.visible = visible;
  window.event(window.token, MX_VISIBILITY, 0, 0, 0, 0, visible, 0, NULL);
  if (window.visible) host_redraw();
}

static bool background_supported(int background) {
  return background == MX_BACKGROUND_OPAQUE || background == MX_BACKGROUND_TRANSPARENT ||
    (background == MX_BACKGROUND_BLURRED && host_blur_supported());
}

int mxp_window_color_space_supported(int color_space) { return color_space == MX_COLOR_SRGB; }

int mxp_open_placed(int token, const char *title, float width, float height, float min_width,
  float min_height, const void *placement, MxFrame draw, MxEvent event, MxAccessAction access) {
  if (window.token || !draw || !event) return 0;
  const MxWindowPlacement *options = placement;
  int background = options ? options->background : MX_BACKGROUND_OPAQUE;
  if ((options && (options->mode != MX_WINDOWED || options->client_titlebar ||
      !mxp_window_color_space_supported(options->color_space))) ||
      !background_supported(background)) return 0;
  // The host page controls the canvas dimensions.
  window = (BrowserWindow){.token = token, .width = fmaxf(width, min_width),
    .height = fmaxf(height, min_height), .presented = !options || !options->initially_hidden,
    .draw = draw, .event = event, .access = access};
  host_title(title);
  host_background(background == MX_BACKGROUND_OPAQUE, background == MX_BACKGROUND_BLURRED);
  sync_visibility();
  return window.token == token;
}

int mxp_open(int token, const char *title, float width, float height, float min_width,
  float min_height, MxFrame draw, MxEvent event, MxAccessAction access) {
  return mxp_open_placed(token, title, width, height, min_width, min_height, NULL, draw, event, access);
}

void mxp_close(int token) {
  if (!token || window.token != token) return;
  mxp_cancel_path_prompt(path_prompt);
  MxEvent event = window.event;
  window = (BrowserWindow){0};
  host_background(1, 0);
  host_ime(0);
  host_access_begin();
  host_access_end();
  event(token, MX_CLOSE, 0, 0, 0, 0, 0, 0, NULL);
}

int mxp_window_geometry(int token, void *geometry) {
  if (!token || window.token != token || !geometry) return 0;
  *(MxWindowGeometry *)geometry = (MxWindowGeometry){
    .frame = {0, 0, window.width, window.height},
    .content_width = window.width, .content_height = window.height,
  };
  return 1;
}

int mxp_window_mode(int token) { (void)token; return MX_WINDOWED; }
int mxp_window_mode_supported(int token, int mode) { return token && window.token == token && mode == MX_WINDOWED; }
int mxp_set_window_mode(int token, int mode) { return mxp_window_mode_supported(token, mode); }
int mxp_resize_window(int token, float width, float height) {
  (void)token; (void)width; (void)height;
  return 0;
}

int mxp_set_window_title(int token, const char *title) {
  if (!token || window.token != token || !title) return 0;
  host_title(title);
  return 1;
}

int mxp_transparent_windows_supported(void) { return 1; }
int mxp_blurred_windows_supported(void) { return host_blur_supported(); }

int mxp_window_background_supported(int token, int background) {
  return token && token == window.token && background_supported(background);
}

int mxp_set_window_background(int token, int background) {
  if (!mxp_window_background_supported(token, background)) return 0;
  host_background(background == MX_BACKGROUND_OPAQUE, background == MX_BACKGROUND_BLURRED);
  return 1;
}

void mxp_show(int token) {
  if (!token || window.token != token) return;
  bool first = !window.presented;
  window.presented = true;
  sync_visibility();
  if (first && canvas_focused && window.visible)
    window.event(token, MX_FOCUS, 0, 0, 0, 0, 0, -1, NULL);
  if (window.visible) host_show();
}
void mxp_redraw(int token) { if (token && window.token == token && window.visible) host_redraw(); }
void mxp_schedule_frame(int token) { mxp_redraw(token); }
void mxp_animate(int token, int active) {
  if (!token || window.token != token) return;
  window.animated = active != 0;
  if (active) mxp_redraw(token);
}
void mxp_cursor(int token, int cursor) { if (token && window.token == token) host_cursor(cursor); }

void mxp_after(int token, double seconds, void (*run)(int)) {
  Timer *timer = malloc(sizeof(*timer));
  if (!timer) return;
  *timer = (Timer){timers, token, run};
  timers = timer;
  host_timer(token, fmax(0, seconds));
}

void mxp_clipboard_write(const char *text) {
  char *next = strdup(text ? text : "");
  if (!next) return;
  free(clipboard);
  clipboard = next;
  host_clipboard(clipboard);
}
const char *mxp_clipboard_read(void) { return clipboard; }

int mxp_image_clipboard(int token, int request, const uint8_t *png, size_t length,
                        MxClipboardResult complete) {
  if (!token || window.token != token || !complete || clipboard_image_request ||
      (png && (!length || length > MX_CLIPBOARD_LIMIT))) return 0;
  clipboard_image_request = request;
  clipboard_image_result = complete;
  clipboard_writing = png != NULL;
  host_clipboard_image(request, png, length);
  return 1;
}

void mxp_cancel_image_clipboard(int request) {
  if (request != clipboard_image_request) return;
  clipboard_image_request = 0;
  clipboard_image_result = NULL;
  clipboard_writing = false;
}

EXPORT(clipboard_image_pending) int mxw_clipboard_image_pending(int request) {
  return clipboard_image_result && request == clipboard_image_request;
}

EXPORT(clipboard_image_result) void mxw_clipboard_image_result(int request, int status,
  const uint8_t *bytes, size_t length) {
  if (!mxw_clipboard_image_pending(request)) return;
  MxClipboardResult complete = clipboard_image_result;
  if (clipboard_writing && status == MX_CLIP_PNG) {
    free(clipboard);
    clipboard = NULL;
  }
  mxp_cancel_image_clipboard(request);
  complete(request, status, bytes, length);
}

void mxp_ime_enable(int token, int active) { if (token && window.token == token) host_ime(active); }
void mxp_ime_anchor(int token, float x, float y, float height, const char *text, long start, long end) {
  if (token && window.token == token) host_ime_anchor(x, y, height, text, start, end);
}

void mxp_access_begin(int token) { if (token && window.token == token) host_access_begin(); }
void mxp_access_add(int token, const char *id, const char *parent, int role, const char *label, const char *value,
  float x, float y, float w, float h, int focused, int focusable, int disabled, long anchor, long caret) {
  (void)anchor; (void)caret;
  if (token && window.token == token)
    host_access_add(id, parent, role, label, value, x, y, w, h, focused, focusable, disabled);
}
void mxp_access_end(int token) { if (token && window.token == token) host_access_end(); }

EXPORT(start) int start(int reduced_motion) { return mxw_start_app(reduced_motion); }
EXPORT(destroy) void destroy(void) { mxw_stop_app(); }
EXPORT(reduce_motion) void reduce_motion(int reduced_motion) { mxw_reduce_motion(reduced_motion); }
EXPORT(work_ready) void mxw_work_ready(void) { if (work_ready) work_ready(); }
EXPORT(display_changed) void mxw_display_changed(void) { if (display_changed) display_changed(); }
EXPORT(system_appearance) void mxw_system_appearance(int dark) {
  int next = dark ? MX_APPEARANCE_DARK : MX_APPEARANCE_LIGHT;
  if (appearance == next) return;
  appearance = next;
  if (appearance_changed) appearance_changed();
}

EXPORT(paint) const SceneData *paint(float width, float height, float scale) {
  if (!window.token || !window.visible) return NULL;
  void *canvas = mxw_frame_begin(scale);
  if (!canvas) return NULL;
  window.width = width;
  window.height = height;
  window.draw(window.token, canvas, width, height, mxp_now());
  if (window.animated) mxp_redraw(window.token);
  return mxw_frame_finish();
}

EXPORT(event) int event(int kind, float x, float y, float dx, float dy, int key, int modifiers,
  const char *text) {
  if (kind == MX_VISIBILITY) {
    page_visible = key != 0;
    sync_visibility();
    return 0;
  }
  if (kind == MX_FOCUS || kind == MX_BLUR) canvas_focused = kind == MX_FOCUS;
  if (!window.token || !window.presented) return 0;
  return window.event(window.token, kind, x, y, dx, dy, key, modifiers, text);
}

EXPORT(access) int mxw_access_action(const char *id, int command, const char *value) {
  return window.visible && window.access ? window.access(window.token, id, command, value, 0, 0) : 0;
}

EXPORT(timer) void timer(int token) {
  for (Timer **link = &timers; *link; link = &(*link)->next) {
    Timer *timer = *link;
    if (timer->token != token) continue;
    *link = timer->next;
    void (*run)(int) = timer->run;
    free(timer);
    run(token);
    return;
  }
}
