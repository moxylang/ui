#include "window.h"
#include "type.h"
#include "access/index.h"

#include <math.h>
#include <errno.h>
#include <sys/eventfd.h>
#include <unistd.h>

typedef struct Job {
  struct Job *next;
  uint64_t due;
  int token;
  void (*run)(int);
} Job;

static MxWindow *windows;
static MxGpu *device;
static Job *jobs;
static const MxHost *host;
static bool running;
static bool window_work;
static uint64_t epoch;
static void (*displays_changed)(void);
static MxKeyboardLayout keyboard_layout;
static void (*work_ready)(void);
static GMutex work_lock;
static int work_fd = -1;

int mxp_watch_work(void (*ready)(void)) {
  g_mutex_lock(&work_lock);
  if (ready && work_fd < 0) work_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  if (!ready && work_fd >= 0) {
    close(work_fd);
    work_fd = -1;
  }
  work_ready = work_fd >= 0 ? ready : NULL;
  g_mutex_unlock(&work_lock);
  return work_ready != NULL;
}

void mxp_wake(void) {
  uint64_t one = 1;
  g_mutex_lock(&work_lock);
  if (work_fd >= 0) (void)write(work_fd, &one, sizeof(one));
  g_mutex_unlock(&work_lock);
}

int mx_work_fd(void) { return work_fd; }

static bool desktop_pending(void) {
  return mx_settings_watched() || mx_power_watched() || mx_prompt_pending() || mx_launch_pending() ||
    mx_idle_sleep_pending();
}

static int append_context_poll(GArray *polls, GMainContext *context, int timeout) {
  int priority, due, needed, capacity = 8;
  guint first = polls->len;
  bool ready = g_main_context_prepare(context, &priority);
  for (;;) {
    g_array_set_size(polls, first + capacity);
    GPollFD *service = &g_array_index(polls, GPollFD, first);
    needed = g_main_context_query(context, priority, &due, service, capacity);
    if (needed <= capacity) break;
    capacity = needed;
  }
  g_array_set_size(polls, first + needed);
  if (ready) due = 0;
  return due >= 0 && (timeout < 0 || due < timeout) ? due : timeout;
}

int mx_desktop_poll(struct pollfd *sockets, nfds_t count, int timeout) {
  if (timeout == 0) return poll(sockets, count, timeout);
  GMainContext *desktop = desktop_pending() ? g_main_context_default() : NULL;
  GMainContext *access = mx_ax_context();
  bool has_desktop = desktop && g_main_context_acquire(desktop);
  bool has_access = access && g_main_context_acquire(access);
  if (!has_desktop && !has_access) return poll(sockets, count, timeout);

  GArray *polls = g_array_sized_new(FALSE, FALSE, sizeof(GPollFD), count + 8);
  g_array_set_size(polls, count);
  for (nfds_t i = 0; i < count; i++)
    g_array_index(polls, GPollFD, i) = (GPollFD){sockets[i].fd, sockets[i].events, 0};
  if (has_desktop) timeout = append_context_poll(polls, desktop, timeout);
  if (has_access) timeout = append_context_poll(polls, access, timeout);

  // Keep both contexts owned so new sources wake the native poll.
  int result = g_poll((GPollFD *)polls->data, polls->len, timeout);
  int failure = errno;
  if (has_access) g_main_context_release(access);
  if (has_desktop) g_main_context_release(desktop);
  for (nfds_t i = 0; i < count; i++) sockets[i].revents = g_array_index(polls, GPollFD, i).revents;
  g_array_unref(polls);
  // dispatch on the next loop pass, after Wayland releases its prepared read
  errno = failure;
  return result;
}

static void dispatch_work(void) {
  uint64_t count;
  if (work_fd >= 0 && read(work_fd, &count, sizeof(count)) == sizeof(count) && work_ready)
    work_ready();
}

static uint64_t ticks(void) { return (uint64_t)g_get_monotonic_time() * 1000; }

double mxp_now(void) { return (ticks() - epoch) / 1e9; }
const char *mxp_backend(void) { return "wgpu · Vulkan"; }
int mxp_primary_modifier(void) { return MX_CONTROL; }
int mxp_default_text_rendering(void) { return MX_TEXT_SUBPIXEL; }

int mxp_subpixel_text_supported(int token) {
  MxWindow *window = mx_find_window(token);
  return window && mx_renderer_lcd_supported(window->renderer);
}

void mxp_prepare(void) {
  const char *requested = g_getenv("MOXY_WINDOW_SYSTEM");
  bool wayland = requested ? g_str_equal(requested, "wayland")
    : g_getenv("WAYLAND_DISPLAY") || g_getenv("WAYLAND_SOCKET");
#if MOXY_WAYLAND
  if (wayland && mx_wayland_host.prepare()) host = &mx_wayland_host;
#endif
  if (!host && (!requested || !wayland) && mx_x11_host.prepare()) host = &mx_x11_host;
  if (!host) {
    g_printerr("Moxy UI: could not connect to the %s display\n", wayland ? "Wayland" : "X11");
    return;
  }
  epoch = ticks();
  mx_ax_start();
}

MxWindow *mx_find_window(int token) {
  for (MxWindow *w = windows; w; w = w->next)
    if (w->token == token && !w->closing) return w;
  return NULL;
}

static void present_window(MxWindow *window, bool activate) {
  window->presented = true;
  host->show(window, activate);
}

bool mx_raise_window(MxWindow *window) {
  bool first = !window->presented;
  if (first) present_window(window, true);
  return host->raise(window) || first;
}

void mx_window_geometry(MxWindow *window, int *x, int *y, int *width, int *height) {
  host->geometry(window, x, y, width, height);
}

float mx_window_input_scale(MxWindow *window) { return host->input_scale(window); }

void mxp_displays(void *context, MxDisplayEmit emit) {
  if (host) host->displays(context, emit);
}

uint64_t mxp_window_display(int token) {
  MxWindow *window = mx_find_window(token);
  return window ? host->window_display(window) : 0;
}

int mxp_window_stack(void *context, MxWindowEmit emit) {
  return host && host->window_stack && emit && host->window_stack(context, emit);
}

void mxp_watch_displays(void (*changed)(void)) { displays_changed = changed; }

void mx_displays_changed(void) { if (displays_changed) displays_changed(); }

void mx_keyboard_layout(const char *name) {
  if (!keyboard_layout) return;
  char *value = name && *name ? g_utf8_make_valid(name, -1) : NULL;
  keyboard_layout(value, value);
  g_free(value);
}

void mxp_watch_keyboard_layout(MxKeyboardLayout receive) {
  keyboard_layout = receive;
  if (receive && host) host->keyboard_layout();
}

static void destroy_window(MxWindow *w) {
  mx_ax_remove_window(w->token);
  mx_renderer_free(w->renderer);
  mxg_target_free(w->target);
  host->destroy(w);
  g_free(w->title);
  g_free(w);
}

static void reap_windows(void) {
  for (MxWindow **position = &windows; *position;) {
    MxWindow *w = *position;
    if (w->closing) {
      *position = w->next;
      destroy_window(w);
    } else {
      position = &w->next;
    }
  }
}

void mxp_shutdown(void) {
  mxp_watch_work(NULL);
  mx_prompt_shutdown();
  while (windows) {
    MxWindow *w = windows;
    windows = w->next;
    destroy_window(w);
  }
  while (jobs) {
    Job *job = jobs;
    jobs = job->next;
    g_free(job);
  }
  mxg_free(device);
  device = NULL;
  mx_ax_stop();
  mxt_reset();
  if (host) host->shutdown();
  host = NULL;
}

int mxp_window_color_space_supported(int color_space) { return color_space == MX_COLOR_SRGB; }

int mxp_snapshot_color_space(const char *path, int width, int height, int color_space, MxFrame draw) {
  return mxp_window_color_space_supported(color_space) && mxp_snapshot(path, width, height, draw);
}

int mxp_open_placed(int token, const char *title, float width, float height, float min_width,
                    float min_height, const void *placement, MxFrame draw, MxEvent event,
                    MxAccessAction access) {
  if (!host) return 0;
  const MxWindowPlacement *options = placement;
  if (options && (!mxp_window_color_space_supported(options->color_space) ||
      (options->client_titlebar && !mxp_client_titlebar_supported()))) return 0;
  int background = options ? options->background : MX_BACKGROUND_OPAQUE;
  if (background != MX_BACKGROUND_OPAQUE && background != MX_BACKGROUND_TRANSPARENT &&
      (background != MX_BACKGROUND_BLURRED || !mxp_blurred_windows_supported())) return 0;
  if (!device) device = mxg_new();
  if (!device) return 0;
  MxWindow *window = g_new0(MxWindow, 1);
  *window = (MxWindow){
    .title = g_strdup(title ? title : "Moxy UI"),
    .next = windows, .draw = draw, .event = event, .access = access, .token = token, .dirty = true,
  };
  if (!host->open(window, device, width, height, min_width, min_height, placement)) {
    g_printerr("Moxy UI: could not open a window for %s\n", window->title);
    g_free(window->title);
    g_free(window);
    return 0;
  }
  if (background != MX_BACKGROUND_OPAQUE) {
    if (!mxg_set_transparency(window->target, true) ||
        (background == MX_BACKGROUND_BLURRED && !host->set_blur(window, true))) {
      destroy_window(window);
      return 0;
    }
    window->transparent = true;
  }
  window->renderer = mx_renderer_new(device, window->target);
  if (!window->renderer) {
    destroy_window(window);
    return 0;
  }
  windows = window;
  window_work = true;
  mx_ax_add_window(window);
  if (!options || !options->initially_hidden)
    present_window(window, !options || !options->initially_unfocused);
  return 1;
}

int mxp_open(int token, const char *title, float width, float height, float min_width,
             float min_height, MxFrame draw, MxEvent event, MxAccessAction access) {
  return mxp_open_placed(token, title, width, height, min_width, min_height, NULL, draw, event, access);
}

int mxp_window_geometry(int token, void *geometry) {
  MxWindow *window = mx_find_window(token);
  return window && geometry && host->desktop_geometry(window, geometry);
}

int mxp_window_placement_supported(void) { return host == &mx_x11_host; }

int mxp_unfocused_windows_supported(void) {
  return host == &mx_x11_host && mx_x11_supports_unfocused_windows();
}

int mxp_blurred_windows_supported(void) {
  return host && host->blur_supported && host->blur_supported() &&
    (!windows || mxg_transparency_supported(windows->target));
}

int mxp_transparent_windows_supported(void) {
  if (host == &mx_x11_host) return mx_x11_transparent_windows_supported();
#if MOXY_WAYLAND
  if (host == &mx_wayland_host) return !windows || mxg_transparency_supported(windows->target);
#endif
  return 0;
}

int mxp_window_background_supported(int token, int background) {
  MxWindow *window = mx_find_window(token);
  if (!window) return 0;
  if (background == MX_BACKGROUND_BLURRED)
    return host->blur_supported && host->blur_supported() && mxg_transparency_supported(window->target);
  return background == MX_BACKGROUND_OPAQUE || (background == MX_BACKGROUND_TRANSPARENT &&
    (host != &mx_x11_host || mx_x11_compositor_active()) && mxg_transparency_supported(window->target));
}

int mxp_set_window_background(int token, int background) {
  if (!mxp_window_background_supported(token, background)) return 0;
  MxWindow *window = mx_find_window(token);
  bool transparent = background != MX_BACKGROUND_OPAQUE;
  if (host->set_blur && !host->set_blur(window, background == MX_BACKGROUND_BLURRED)) return 0;
  if (!mxg_set_transparency(window->target, transparent)) return 0;
  window->transparent = transparent;
  mxp_redraw(token);
  return 1;
}

int mxp_window_mode(int token) {
  MxWindow *window = mx_find_window(token);
  return window ? host->mode(window) : MX_WINDOWED;
}

int mxp_window_mode_supported(int token, int mode) {
  MxWindow *window = mx_find_window(token);
  return window && host->mode_supported(window, mode);
}

int mxp_set_window_mode(int token, int mode) {
  MxWindow *window = mx_find_window(token);
  return window && host->set_mode(window, mode);
}

int mxp_resize_window(int token, float width, float height) {
  MxWindow *window = mx_find_window(token);
  return window && host->resize(window, width, height);
}

int mxp_set_window_title(int token, const char *title) {
  MxWindow *window = mx_find_window(token);
  if (!window || !title) return 0;
  char *name = g_strdup(title);
  g_free(window->title);
  window->title = name;
  host->set_title(window, name);
  mx_ax_window_title(token, name);
  return 1;
}

int mxp_client_titlebar_supported(void) {
  if (host == &mx_x11_host) return mx_x11_supports_client_titlebar();
#if MOXY_WAYLAND
  if (host == &mx_wayland_host) return 1;
#endif
  return 0;
}

int mxp_window_chrome(int token, void *insets) {
  MxWindow *w = mx_find_window(token);
  return w && host->chrome ? host->chrome(w, insets) : 0;
}

int mxp_window_action(int token, int action) {
  MxWindow *w = mx_find_window(token);
  return w && host->window_action && host->window_action(w, action);
}

int mxp_window_minimize_supported(int token) {
  MxWindow *window = mx_find_window(token);
  return window && host->minimize(window, false);
}

int mxp_minimize_window(int token) {
  MxWindow *window = mx_find_window(token);
  return window && host->minimize(window, true);
}

void mxp_show(int token) {
  MxWindow *w = mx_find_window(token);
  if (w) mx_raise_window(w);
}

void mxp_close(int token) {
  MxWindow *w = mx_find_window(token);
  if (!w) return;
  w->closing = true;
  window_work = true;
  w->event(token, MX_CLOSE, 0, 0, 0, 0, 0, 0, NULL);
}

void mx_request_window_close(MxWindow *window) {
  int token = window->token;
  if (!window->event || window->event(token, MX_CLOSE_REQUEST, 0, 0, 0, 0, 0, 0, NULL) >= 0)
    mxp_close(token);
}

void mxp_redraw(int token) {
  MxWindow *w = mx_find_window(token);
  if (!w) return;
  w->dirty = true;
  window_work |= w->visible;
}

void mxp_schedule_frame(int token) {
  MxWindow *w = mx_find_window(token);
  if (!w) return;
  w->frame_requested = true;
  window_work |= w->visible;
}

void mx_window_set_visible(MxWindow *window, bool visible) {
  if (window->visible == visible || window->closing) return;
  window->visible = visible;
  window->dirty = true;
  window->frame_clock.due = 0;
  window_work |= visible;
  if (window->event) window->event(window->token, MX_VISIBILITY, 0, 0, 0, 0, visible, 0, NULL);
}

void mxp_animate(int token, int active) {
  MxWindow *w = mx_find_window(token);
  if (w) {
    w->animated = active;
    w->dirty = true;
    window_work |= w->visible;
  }
}

void mxp_after(int token, double seconds, void (*run)(int)) {
  uint64_t delay = seconds > 0 ? (uint64_t)(fmin(seconds, 365 * 86400.0) * 1e9) : 0;
  Job *job = g_new(Job, 1);
  *job = (Job){.due = ticks() - epoch + delay, .token = token, .run = run};
  Job **at = &jobs;
  while (*at && (*at)->due <= job->due) at = &(*at)->next;
  job->next = *at;
  *at = job;
}

static void dispatch_jobs(uint64_t now) {
  while (running && jobs && jobs->due <= now) {
    Job *job = jobs;
    jobs = job->next;
    job->run(job->token);
    g_free(job);
  }
}

static void paint_window(MxWindow *w, int width, int height, float scale) {
  MxGpuFrame *target = mxg_acquire(device, w->target, width, height);
  if (!target) {
    w->dirty = true;
    return;
  }
  float logical_w = width / scale, logical_h = height / scale;
  float alpha = w->transparent ? 0 : 1;
  mx_begin_frame(w->renderer);
  MxRenderFrame frame = {.renderer = w->renderer, .scale = scale};
  w->dirty = false;
  w->frame_requested = false;
  w->draw(w->token, &frame, logical_w, logical_h, (ticks() - epoch) / 1e9);
  if (host->frame_pending && !w->closing) host->frame_pending(w, true);
  bool painted = mx_render(w->renderer, target, logical_w, logical_h, alpha);
  mxg_frame_free(target);
  if (!painted) {
    if (host->frame_pending) host->frame_pending(w, false);
    w->dirty = true;
  }
}

int mxp_run_loop(int manual_lifetime) {
  if (!host || (!manual_lifetime && !windows)) return 0;
  running = true;
  while (running) {
    host->pump(0);
    dispatch_work();
    uint64_t now = ticks() - epoch;
    dispatch_jobs(now);
    mx_ax_pump();
    if (desktop_pending()) {
      for (unsigned i = 0; i < 32 && g_main_context_iteration(NULL, FALSE); i++);
    }
    reap_windows();
    if (!running) break;

    double deadline = INFINITY;
    window_work = false;
    for (MxWindow *w = windows; running && w; w = w->next) {
      int width = 0, height = 0;
      float scale = 1;
      if (w->closing || !w->visible || (!w->dirty && !w->frame_requested && !w->animated) ||
          !host->drawable(w, &width, &height, &scale) || width <= 0 || height <= 0) continue;
      mx_frame_rate(&w->frame_clock, host->window_hz ? host->window_hz(w) : 0);
      double time = (ticks() - epoch) / 1e9;
      if (w->dirty || time >= w->frame_clock.due) {
        mx_frame_tick(&w->frame_clock, time);
        paint_window(w, width, height, scale);
      }
      if (w->dirty || w->frame_requested || w->animated)
        deadline = fmin(deadline, w->frame_clock.due);
    }
    if (!running) break;

    // a frame callback can schedule work on a window already visited
    if (window_work) {
      for (MxWindow *w = windows; w; w = w->next) {
        if (w->closing) deadline = 0;
        else if (w->visible && (w->dirty || w->frame_requested || w->animated))
          deadline = fmin(deadline, w->frame_clock.due);
      }
    }
    if (jobs) deadline = fmin(deadline, jobs->due / 1e9);
    int timeout = -1;
    if (isfinite(deadline)) {
      double delay = deadline - (ticks() - epoch) / 1e9;
      timeout = (int)fmin(INT32_MAX, ceil(fmax(0, delay) * 1000));
    }
    host->pump(timeout);
  }
  return 1;
}

void mxp_run(void) { (void)mxp_run_loop(0); }

void mxp_quit(void) { running = false; }

void mx_prompt_parent(MxWindow *window, int request) {
  if (host->prompt_parent) host->prompt_parent(window, request);
  else mx_prompt_ready(request, "");
}

void mxp_cursor(int token, int cursor) {
  MxWindow *w = mx_find_window(token);
  if (w) host->cursor(w, cursor);
}

void mxp_clipboard_write(const char *text) {
  if (host) host->clipboard_write(text);
}

const char *mxp_clipboard_read(void) { return host ? host->clipboard_read() : NULL; }

int mxp_image_clipboard(int token, int request, const uint8_t *png, size_t length,
                        MxClipboardResult complete) {
  if (!mx_find_window(token) || !complete || !host->image_clipboard ||
      (png && (!length || length > MX_CLIPBOARD_LIMIT))) return 0;
  host->image_clipboard(request, png, length, complete);
  return 1;
}

void mxp_cancel_image_clipboard(int request) { (void)request; }

int mxp_drag_supported(void) {
  return host && host->drag_export && (!host->drag_supported || host->drag_supported());
}

int mxp_drag_export(int token, const char *text, const char *file) {
  MxWindow *w = mx_find_window(token);
  return w && host->drag_export && host->drag_export(w, text, file);
}

char *mx_local_file_uri(const char *path) {
  if (!path || !*path) return NULL;
  char *cwd = g_get_current_dir();
  char *absolute = g_canonicalize_filename(path, cwd);
  g_free(cwd);
  if (!g_file_test(absolute, G_FILE_TEST_EXISTS) && !g_path_is_absolute(path)) {
    char *program = g_file_read_link("/proc/self/exe", NULL);
    if (program) {
      char *directory = g_path_get_dirname(program);
      g_free(absolute);
      absolute = g_canonicalize_filename(path, directory);
      g_free(directory);
      g_free(program);
    }
  }
  char *uri = g_file_test(absolute, G_FILE_TEST_EXISTS)
    ? g_filename_to_uri(absolute, NULL, NULL) : NULL;
  g_free(absolute);
  return uri;
}

char *mx_drag_file_uri(const char *path) {
  char *uri = mx_local_file_uri(path);
  if (!uri) return NULL;
  char *list = g_strconcat(uri, "\r\n", NULL);
  g_free(uri);
  return list;
}

void mxp_ime_enable(int token, int active) {
  MxWindow *w = mx_find_window(token);
  if (w) host->ime_enable(w, active);
}

void mxp_ime_anchor(int token, float x, float y, float height, const char *text, long start, long end) {
  MxWindow *w = mx_find_window(token);
  if (w) host->ime_anchor(w, x, y, height, text, start, end);
}

bool mx_drop_uris(MxWindow *window, float x, float y, const char *text) {
  bool accepted = false;
  char **uris = g_uri_list_extract_uris(text);
  for (int i = 0; uris[i] && !window->closing; i++) {
    char *hostname = NULL;
    char *path = g_filename_from_uri(uris[i], &hostname, NULL);
    if (path && (!hostname || !g_ascii_strcasecmp(hostname, "localhost") ||
        !g_ascii_strcasecmp(hostname, g_get_host_name()))) {
      accepted |= window->event(window->token, MX_DROP_FILE, x, y, 0, 0, 0, 0, path) != 0;
    }
    g_free(path);
    g_free(hostname);
  }
  g_strfreev(uris);
  return accepted;
}
