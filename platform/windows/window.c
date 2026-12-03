#include "index.h"

#include <dwmapi.h>
#include <math.h>
#include <ole2.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct Job {
  struct Job *next;
  double due;
  int token;
  void (*run)(int);
} Job;

static const WCHAR window_class[] = L"MoxyWindow";
static enum { CompositionUntested, CompositionReady, CompositionUnavailable } composition;
static HINSTANCE instance;
static MxWindow *windows;
static MxGpu *gpu;
static Job *jobs;
static LARGE_INTEGER counter_start, counter_rate;
static DWORD ui_thread;
static SRWLOCK work_lock = SRWLOCK_INIT;
static HANDLE work_event;
static void (*work_ready)(void);
static bool running, ole, window_work;

static double ticks(void) {
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  return (double)(now.QuadPart - counter_start.QuadPart) / counter_rate.QuadPart;
}

double mxp_now(void) { return counter_rate.QuadPart ? ticks() : 0; }

MxWindow *mx_win_find(int token) {
  for (MxWindow *w = windows; w; w = w->next)
    if (w->token == token && !w->closing) return w;
  return NULL;
}

typedef struct {
  void *context;
  MxWindowEmit emit;
} WindowStack;

static BOOL CALLBACK emit_stacked_window(HWND handle, LPARAM state) {
  WindowStack *stack = (WindowStack *)state;
  for (MxWindow *w = windows; w; w = w->next) {
    if (w->hwnd != handle || w->closing) continue;
    if (IsWindowVisible(handle) && !IsIconic(handle)) stack->emit(stack->context, w->token);
    break;
  }
  return TRUE;
}

int mxp_window_stack(void *context, MxWindowEmit emit) {
  if (!instance || !emit) return 0;
  WindowStack stack = {context, emit};
  return EnumWindows(emit_stacked_window, (LPARAM)&stack) != 0;
}

static void update_visibility(MxWindow *w) {
  if (!w->renderer) return;
  bool visible = IsWindowVisible(w->hwnd) && !IsIconic(w->hwnd);
  if (visible == w->visible) return;
  w->visible = visible;
  w->dirty = true;
  w->frame_clock.due = 0;
  window_work |= visible;
  if (w->event) w->event(w->token, MX_VISIBILITY, 0, 0, 0, 0, visible, 0, NULL);
}

static void update_frame_rate(MxWindow *w, bool changed) {
  HMONITOR monitor = MonitorFromWindow(w->hwnd, MONITOR_DEFAULTTONEAREST);
  if (!changed && w->frame_monitor == monitor && w->frame_clock.interval > 0) return;
  w->frame_monitor = monitor;
  mx_frame_rate(&w->frame_clock, mx_win_monitor_hz(monitor));
}

static void paint(MxWindow *w, double now) {
  if (!w->renderer || w->closing || w->painting || !w->visible) return;
  mx_frame_tick(&w->frame_clock, now);
  RECT client;
  if (!GetClientRect(w->hwnd, &client) || client.right <= 0 || client.bottom <= 0) return;
  w->painting = true;
  MxGpuFrame *target = mxg_acquire(gpu, w->target, client.right, client.bottom);
  if (!target) {
    w->painting = false;
    return;
  }
  float width = client.right / w->scale, height = client.bottom / w->scale;
  float alpha = w->background == MX_BACKGROUND_OPAQUE ? 1 : 0;
  MxRenderFrame frame = {.renderer = w->renderer, .scale = w->scale};
  w->dirty = false;
  w->frame_requested = false;
  mx_begin_frame(w->renderer);
  w->draw(w->token, &frame, width, height, ticks());
  w->dirty |= !mx_render(w->renderer, target, width, height, alpha);
  mxg_frame_free(target);
  w->painting = false;
}

static void minimum_size(MxWindow *w, MINMAXINFO *limits) {
  if (w->min_width <= 0 && w->min_height <= 0) return;
  UINT dpi = GetDpiForWindow(w->hwnd);
  float height = w->min_height + (w->client_titlebar ? MX_TITLEBAR_HEIGHT : 0);
  RECT rect = {0, 0, lroundf(w->min_width * w->scale), lroundf(height * w->scale)};
  AdjustWindowRectExForDpi(&rect, GetWindowLongW(w->hwnd, GWL_STYLE), FALSE,
    GetWindowLongW(w->hwnd, GWL_EXSTYLE), dpi ? dpi : 96);
  if (w->min_width > 0 && limits->ptMinTrackSize.x < rect.right - rect.left)
    limits->ptMinTrackSize.x = rect.right - rect.left;
  if (w->min_height > 0 && limits->ptMinTrackSize.y < rect.bottom - rect.top)
    limits->ptMinTrackSize.y = rect.bottom - rect.top;
}

static LRESULT CALLBACK message(HWND hwnd, UINT kind, WPARAM key, LPARAM data) {
  if (kind == WM_NCCREATE) {
    CREATESTRUCTW *create = (CREATESTRUCTW *)data;
    MxWindow *w = create->lpCreateParams;
    w->hwnd = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)w);
    return DefWindowProcW(hwnd, kind, key, data);
  }
  MxWindow *w = (MxWindow *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
  if (!w || w->closing) {
    if (kind == WM_DROPFILES) {
      DragFinish((HDROP)key);
      return 0;
    }
    return DefWindowProcW(hwnd, kind, key, data);
  }
  switch (kind) {
    case WM_PAINT: {
      PAINTSTRUCT update;
      BeginPaint(hwnd, &update);
      EndPaint(hwnd, &update);
      w->dirty = true;
      if (running) paint(w, ticks());
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_SIZE:
      w->dirty = true;
      update_visibility(w);
      return 0;
    case WM_DISPLAYCHANGE:
      update_frame_rate(w, true);
      if (w->fullscreen) mx_win_fit_fullscreen(w, NULL);
      mx_win_displays_changed();
      break;
    case WM_SETTINGCHANGE:
      if (key == SPI_SETWORKAREA) mx_win_displays_changed();
      mx_win_appearance_changed();
      break;
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
      mx_win_appearance_changed();
      break;
    case WM_WINDOWPOSCHANGED: {
      const WINDOWPOS *position = (const WINDOWPOS *)data;
      update_visibility(w);
      if (w->renderer && w->event &&
          (position->flags & (SWP_NOMOVE | SWP_NOSIZE)) != (SWP_NOMOVE | SWP_NOSIZE)) {
        update_frame_rate(w, false);
        w->event(w->token, MX_GEOMETRY, 0, 0, 0, 0, 0, 0, NULL);
      }
      break;
    }
    case WM_DPICHANGED: {
      w->scale = LOWORD(key) / 96.0f;
      RECT *rect = (RECT *)data;
      HMONITOR monitor = w->fullscreen ? MonitorFromRect(rect, MONITOR_DEFAULTTONEAREST) : NULL;
      if (!w->fullscreen || !mx_win_fit_fullscreen(w, monitor)) {
        SetWindowPos(hwnd, NULL, rect->left, rect->top, rect->right - rect->left,
          rect->bottom - rect->top, SWP_NOZORDER | SWP_NOACTIVATE);
      }
      w->dirty = true;
      mx_win_displays_changed();
      return 0;
    }
    case WM_GETMINMAXINFO:
      minimum_size(w, (MINMAXINFO *)data);
      return 0;
    case WM_CLOSE:
      if (!w->event || w->event(w->token, MX_CLOSE_REQUEST, 0, 0, 0, 0, 0, 0, NULL) >= 0)
        mxp_close(w->token);
      return 0;
    case WM_GETOBJECT: {
      LRESULT result = w->access_tree ? mxa_getobject(w->access_tree, key, data) : 0;
      if (result) return result;
      break;
    }
    case MX_WM_ACCESS:
      mx_win_access_dispatch(w);
      return 0;
    case MX_WM_DRAG:
      mx_win_drag_start(w);
      return 0;
    case MX_WM_IME:
      mx_win_ime_sync(w);
      return 0;
    case MX_WM_TITLE_MOVE:
      if (GetAsyncKeyState(VK_LBUTTON) < 0) {
        if (GetCapture() == hwnd) ReleaseCapture();
        return DefWindowProcW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, data);
      }
      return 0;
    case WM_DROPFILES:
      mx_win_drop_files(w, (HDROP)key);
      return 0;
    case WM_INPUTLANGCHANGE:
      mx_win_keyboard_layout();
      break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
      if (kind == WM_KILLFOCUS) {
        w->surrogate = 0;
        w->composing = false;
        w->ime_caret_valid = false;
      } else mx_win_keyboard_layout();
      if (w->renderer) w->event(w->token, kind == WM_SETFOCUS ? MX_FOCUS : MX_BLUR,
        0, 0, 0, 0, 0, kind == WM_SETFOCUS ? mx_win_keyboard_state() : 0, NULL);
      if (!w->closing && w->access_tree) mxa_focus(w->access_tree, kind == WM_SETFOCUS);
      return 0;
    case WM_SETCURSOR:
      if (LOWORD(data) == HTCLIENT) {
        mx_win_cursor(w);
        return TRUE;
      }
      break;
  }
  bool handled = false;
  LRESULT result = mx_win_input(w, kind, key, data, &handled);
  if (!handled) result = mx_win_ime_message(w, kind, key, data, &handled);
  return handled ? result : DefWindowProcW(hwnd, kind, key, data);
}

const char *mxp_backend(void) { return gpu ? mxg_backend(gpu) : "wgpu · Windows"; }
int mxp_primary_modifier(void) { return MX_CONTROL; }
int mxp_default_text_rendering(void) {
  BOOL enabled = FALSE;
  UINT method = 0;
  return SystemParametersInfoW(SPI_GETFONTSMOOTHING, 0, &enabled, 0) && enabled &&
    SystemParametersInfoW(SPI_GETFONTSMOOTHINGTYPE, 0, &method, 0) && method == FE_FONTSMOOTHINGCLEARTYPE
    ? MX_TEXT_SUBPIXEL : MX_TEXT_GRAYSCALE;
}

int mxp_subpixel_text_supported(int token) {
  MxWindow *window = mx_win_find(token);
  return window && mx_renderer_lcd_supported(window->renderer);
}
bool mx_win_on_ui_thread(void) { return ui_thread && ui_thread == GetCurrentThreadId(); }
bool mx_win_ole_ready(void) { return ole; }

void mxp_prepare(void) {
  if (ui_thread) return;
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  instance = GetModuleHandleW(NULL);
  ui_thread = GetCurrentThreadId();
  ole = SUCCEEDED(OleInitialize(NULL));
  QueryPerformanceFrequency(&counter_rate);
  QueryPerformanceCounter(&counter_start);
  WNDCLASSEXW type = {
    .cbSize = sizeof(type), .lpfnWndProc = message, .hInstance = instance,
    .lpszClassName = window_class, .hCursor = LoadCursorW(NULL, IDC_ARROW),
    .hIcon = LoadIconW(NULL, IDI_APPLICATION),
  };
  if (!RegisterClassExW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
    instance = NULL;
}

static void destroy(MxWindow *w) {
  w->closing = true;
  mx_win_drop_revoke(w);
  mx_win_drag_clear(w);
  mx_renderer_free(w->renderer);
  mxg_target_free(w->target);
  if (w->hwnd) {
    SetWindowLongPtrW(w->hwnd, GWLP_USERDATA, 0);
    if (w->access_tree) mxa_free(w->access_tree);
    DestroyWindow(w->hwnd);
  }
  free(w);
}

void mxp_shutdown(void) {
  mxp_watch_work(NULL);
  mx_win_prompts_reset();
  while (windows) {
    MxWindow *w = windows;
    windows = w->next;
    destroy(w);
  }
  while (jobs) {
    Job *job = jobs;
    jobs = job->next;
    free(job);
  }
  mx_win_services_reset();
  mxg_free(gpu);
  gpu = NULL;
  composition = CompositionUntested;
  if (ole) OleUninitialize();
  ole = false;
  ui_thread = 0;
}

static void present_window(MxWindow *w, bool activate) {
  int mode = w->initial_mode;
  w->initial_mode = -1;
  if (mode == MX_FULLSCREEN) mx_win_set_mode(w, mode);
  int show = mode == MX_MAXIMIZED ? SW_SHOWMAXIMIZED : SW_SHOW;
  ShowWindow(w->hwnd, activate ? show : SW_SHOWNA);
  update_visibility(w);
}

static bool backdrop_supported(HWND hwnd) {
  enum DWM_SYSTEMBACKDROP_TYPE material;
  return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &material, sizeof(material)));
}

static bool set_backdrop(HWND hwnd, bool blurred) {
  enum DWM_SYSTEMBACKDROP_TYPE material = blurred ? DWMSBT_TRANSIENTWINDOW : DWMSBT_NONE;
  return SUCCEEDED(DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &material, sizeof(material)));
}

static HWND create_native_window(MxWindow *w, const WCHAR *title, DWORD style, DWORD extended,
  int left, int top, int width, int height) {
  HWND hwnd = CreateWindowExW(extended, window_class, title, style, left, top, width, height,
    NULL, NULL, instance, w);
  if (hwnd && w->client_titlebar) {
    // Creating an overlapped window can add the caption back to the requested style.
    LONG actual = GetWindowLongW(hwnd, GWL_STYLE);
    if (actual & WS_CAPTION) {
      SetWindowLongW(hwnd, GWL_STYLE, actual & ~WS_CAPTION);
      SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
  }
  return hwnd;
}

int mxp_window_color_space_supported(int color_space) { return color_space == MX_COLOR_SRGB; }

int mxp_snapshot_color_space(const char *path, int width, int height, int color_space, MxFrame draw) {
  return mxp_window_color_space_supported(color_space) && mxp_snapshot(path, width, height, draw);
}

int mxp_open_placed(int token, const char *title, float width, float height, float min_width,
  float min_height, const void *raw_placement, MxFrame draw, MxEvent event, MxAccessAction access) {
  if (!instance) return 0;
  const MxWindowPlacement *placement = raw_placement;
  if (placement && !mxp_window_color_space_supported(placement->color_space)) return 0;
  int background = placement ? placement->background : MX_BACKGROUND_OPAQUE;
  if (background < MX_BACKGROUND_OPAQUE || background > MX_BACKGROUND_BLURRED) return 0;
  bool transparent = background != MX_BACKGROUND_OPAQUE;
  bool compose = mxp_transparent_windows_supported() != 0;
  if (transparent && !compose) return 0;
  MxWindow *w = calloc(1, sizeof(*w));
  if (!w) return 0;
  bool unfocused = placement && !placement->initially_hidden && placement->initially_unfocused;
  HMONITOR monitor = NULL;
  MONITORINFO screen = {.cbSize = sizeof(screen)};
  if (placement && (placement->display_id || placement->has_origin)) {
    monitor = (HMONITOR)(uintptr_t)placement->display_id;
    if (!monitor || !GetMonitorInfoW(monitor, &screen)) {
      monitor = MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTOPRIMARY);
      if (!GetMonitorInfoW(monitor, &screen)) monitor = NULL;
    }
  }
  UINT dpi = mx_win_monitor_dpi(monitor);
  *w = (MxWindow){.token = token, .draw = draw, .event = event, .access = access, .dirty = true,
    .initial_mode = placement ? placement->mode : MX_WINDOWED,
    .min_width = min_width, .min_height = min_height, .scale = dpi / 96.0f, .background = background,
    .client_titlebar = placement && placement->client_titlebar};
  DWORD style = WS_OVERLAPPEDWINDOW;
  DWORD extended = compose ? WS_EX_NOREDIRECTIONBITMAP : 0;
  if (placement && placement->fixed_size) style &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
  if (w->client_titlebar) {
    style &= ~WS_CAPTION;
    height += MX_TITLEBAR_HEIGHT;
  }
  RECT size = {0, 0, lroundf(fminf(width, 32767) * w->scale), lroundf(fminf(height, 32767) * w->scale)};
  AdjustWindowRectExForDpi(&size, style, FALSE, extended, dpi);
  int frame_width = size.right - size.left, frame_height = size.bottom - size.top;
  int left = CW_USEDEFAULT, top = CW_USEDEFAULT;
  if (monitor) {
    RECT work = screen.rcWork;
    left = work.left + lroundf(mx_window_offset(work.right - work.left, frame_width,
      placement->x * w->scale, placement->has_origin));
    top = work.top + lroundf(mx_window_offset(work.bottom - work.top, frame_height,
      placement->y * w->scale, placement->has_origin));
  }
  WCHAR *wide = mx_win_utf16(title);
  const char *display_title = wide ? title : "Moxy UI";
  // a window created maximized keeps its restore bounds even when shown with SW_SHOWNA
  if (unfocused && placement->mode == MX_MAXIMIZED) style |= WS_MAXIMIZE;
  const WCHAR *caption = wide ? wide : L"Moxy UI";
  HWND hwnd = create_native_window(w, caption, style, extended, left, top, frame_width, frame_height);
  if (hwnd && compose) {
    RECT client = {0};
    GetClientRect(hwnd, &client);
    w->target = mxg_composition(gpu, hwnd, client.right, client.bottom);
  }
  if (compose && w->target) composition = CompositionReady;
  if (compose && !w->target) {
    if (composition == CompositionUntested) composition = CompositionUnavailable;
    if (hwnd) {
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
      DestroyWindow(hwnd);
    }
    hwnd = transparent ? NULL :
      create_native_window(w, caption, style, 0, left, top, frame_width, frame_height);
  }
  free(wide);
  if (!hwnd) {
    free(w);
    return 0;
  }
  w->blur_supported = w->target && mxg_transparency_supported(w->target) && backdrop_supported(hwnd);
  if (background == MX_BACKGROUND_BLURRED && (!w->blur_supported || !set_backdrop(hwnd, true))) {
    destroy(w);
    return 0;
  }
  dpi = GetDpiForWindow(hwnd);
  if (dpi) w->scale = dpi / 96.0f;
  if (gpu && !w->target) w->target = mxg_hwnd(gpu, hwnd, instance);
  if (w->target) w->renderer = mx_renderer_new(gpu, w->target);
  if (!w->renderer) {
    fprintf(stderr, "Moxy UI: could not initialize a Windows GPU surface\n");
    destroy(w);
    return 0;
  }
  w->next = windows;
  windows = w;
  update_frame_rate(w, true);
  window_work = true;
  if (access) w->access_tree = mxa_new(hwnd, MX_WM_ACCESS, display_title, GetFocus() == hwnd);
  mx_win_drop_register(w);
  mx_win_ime_init(w);
  if (!placement || !placement->initially_hidden) present_window(w, !unfocused);
  return 1;
}

int mxp_open(int token, const char *title, float width, float height, float min_width,
             float min_height, MxFrame draw, MxEvent event, MxAccessAction access) {
  return mxp_open_placed(token, title, width, height, min_width, min_height, NULL, draw, event, access);
}

void mxp_close(int token) {
  MxWindow *w = mx_win_find(token);
  if (!w) return;
  w->closing = true;
  window_work = true;
  mx_win_prompt_close_owner(token);
  w->event(token, MX_CLOSE, 0, 0, 0, 0, 0, 0, NULL);
}

void mxp_show(int token) {
  MxWindow *w = mx_win_find(token);
  if (!w) return;
  if (w->initial_mode >= 0) present_window(w, true);
  else if (IsIconic(w->hwnd)) ShowWindow(w->hwnd, SW_RESTORE);
  else if (!IsWindowVisible(w->hwnd)) ShowWindow(w->hwnd, SW_SHOW);
  SetForegroundWindow(w->hwnd);
}

int mxp_unfocused_windows_supported(void) { return 1; }
int mxp_transparent_windows_supported(void) {
  if (!instance || !mx_win_on_ui_thread() || composition == CompositionUnavailable) return 0;
  if (!gpu) gpu = mxg_new();
  return gpu && mxg_composition_available(gpu);
}
int mxp_blurred_windows_supported(void) {
  if (!mxp_transparent_windows_supported()) return 0;
  for (MxWindow *w = windows; w; w = w->next)
    if (!w->closing && mxg_transparency_supported(w->target)) return w->blur_supported;

  // The capability can be queried before the application opens its first window.
  HWND probe = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP, L"STATIC", NULL, WS_OVERLAPPEDWINDOW,
    0, 0, 1, 1, NULL, NULL, instance, NULL);
  if (!probe) return 0;
  bool supported = backdrop_supported(probe);
  DestroyWindow(probe);
  return supported;
}
int mxp_window_background_supported(int token, int background) {
  MxWindow *w = mx_win_find(token);
  if (!w) return 0;
  if (background == MX_BACKGROUND_OPAQUE) return 1;
  if (background == MX_BACKGROUND_BLURRED) return w->blur_supported;
  return background == MX_BACKGROUND_TRANSPARENT && mxg_transparency_supported(w->target);
}
int mxp_set_window_background(int token, int background) {
  if (!mxp_window_background_supported(token, background)) return 0;
  MxWindow *w = mx_win_find(token);
  if (w->background == background) return 1;
  if (!mxg_set_transparency(w->target, background != MX_BACKGROUND_OPAQUE)) return 0;
  bool blurred = background == MX_BACKGROUND_BLURRED;
  if ((blurred || w->background == MX_BACKGROUND_BLURRED) && !set_backdrop(w->hwnd, blurred)) return 0;
  w->background = background;
  mxp_redraw(token);
  return 1;
}

int mxp_window_minimize_supported(int token) {
  MxWindow *window = mx_win_find(token);
  return window && window->initial_mode < 0 && IsWindowVisible(window->hwnd);
}

int mxp_minimize_window(int token) {
  if (!mxp_window_minimize_supported(token)) return 0;
  MxWindow *window = mx_win_find(token);
  return IsIconic(window->hwnd) || ShowWindowAsync(window->hwnd, SW_MINIMIZE);
}

int mxp_resize_window(int token, float width, float height) {
  MxWindow *w = mx_win_find(token);
  if (!w || IsIconic(w->hwnd)) return 0;
  HWND hwnd = w->hwnd;
  UINT dpi = GetDpiForWindow(hwnd);
  if (w->client_titlebar && !w->fullscreen) height += MX_TITLEBAR_HEIGHT;
  RECT rect = {0, 0, lroundf(fmaxf(1, fminf(width * w->scale, 32767))),
    lroundf(fmaxf(1, fminf(height * w->scale, 32767)))};
  if (!AdjustWindowRectExForDpi(&rect, GetWindowLongW(hwnd, GWL_STYLE), FALSE,
      GetWindowLongW(hwnd, GWL_EXSTYLE), dpi ? dpi : 96)) return 0;
  return SetWindowPos(hwnd, NULL, 0, 0, rect.right - rect.left, rect.bottom - rect.top,
    SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0;
}

int mxp_set_window_title(int token, const char *title) {
  MxWindow *window = mx_win_find(token);
  if (!window) return 0;
  WCHAR *wide = mx_win_utf16(title);
  if (!wide) return 0;
  BOOL changed = SetWindowTextW(window->hwnd, wide);
  free(wide);
  if (changed && window->access_tree) mxa_set_title(window->access_tree, title);
  return changed != 0;
}

void mxp_redraw(int token) {
  MxWindow *w = mx_win_find(token);
  if (!w) return;
  w->dirty = true;
  window_work |= w->visible;
}

void mxp_schedule_frame(int token) {
  MxWindow *w = mx_win_find(token);
  if (!w) return;
  w->frame_requested = true;
  window_work |= w->visible;
}

void mxp_animate(int token, int active) {
  MxWindow *w = mx_win_find(token);
  if (w) {
    w->animated = active != 0;
    w->dirty = true;
    window_work |= w->visible;
  }
}

void mxp_cursor(int token, int cursor) {
  MxWindow *w = mx_win_find(token);
  if (!w || cursor < 0 || cursor >= MX_CURSOR_COUNT) return;
  w->cursor = cursor;
  if (w->inside) mx_win_cursor(w);
}

void mxp_after(int token, double seconds, void (*run)(int)) {
  Job *job = malloc(sizeof(*job));
  if (!job) return;
  *job = (Job){.token = token, .due = ticks() + fmax(0, seconds), .run = run};
  Job **at = &jobs;
  while (*at && (*at)->due <= job->due) at = &(*at)->next;
  job->next = *at;
  *at = job;
}

int mxp_watch_work(void (*ready)(void)) {
  AcquireSRWLockExclusive(&work_lock);
  if (ready && !work_event) work_event = CreateEventW(NULL, FALSE, FALSE, NULL);
  if (!ready && work_event) {
    CloseHandle(work_event);
    work_event = NULL;
  }
  work_ready = work_event ? ready : NULL;
  ReleaseSRWLockExclusive(&work_lock);
  return work_ready != NULL;
}

void mxp_wake(void) {
  AcquireSRWLockShared(&work_lock);
  if (work_event) SetEvent(work_event);
  ReleaseSRWLockShared(&work_lock);
}

void mxp_quit(void) {
  running = false;
  if (ui_thread) PostThreadMessageW(ui_thread, WM_NULL, 0, 0);
}

static void pump(void) {
  MSG msg;
  while (running && PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
    if (msg.message == WM_QUIT) {
      running = false;
      break;
    }
    bool key = msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN;
    MxWindow *w = NULL;
    if (key) {
      for (w = windows; w && w->hwnd != msg.hwnd; w = w->next) {}
    }
    if (w) w->translate = false;
    DispatchMessageW(&msg);
    if (key && (!w || (w->translate && !w->closing))) TranslateMessage(&msg);
  }
}

int mxp_run_loop(int manual_lifetime) {
  if (!instance || (!manual_lifetime && !windows)) return 0;
  HANDLE timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
    TIMER_MODIFY_STATE | SYNCHRONIZE);
  running = true;
  while (running) {
    pump();
    double now = ticks();
    while (running && jobs && jobs->due <= now) {
      Job *job = jobs;
      jobs = job->next;
      job->run(job->token);
      free(job);
    }
    bool prompts = running && mx_win_prompts_poll();
    double deadline = INFINITY;
    window_work = false;
    for (MxWindow **at = &windows; running && *at;) {
      MxWindow *w = *at;
      if (w->closing) {
        // keep the owner handle until the shell finishes its modal loop
        if (mx_win_prompt_pending(w->token)) { at = &w->next; continue; }
        *at = w->next;
        destroy(w);
        continue;
      }
      if (w->visible && (w->dirty || w->frame_requested || w->animated)) {
        double time = ticks();
        if (w->dirty || time >= w->frame_clock.due) paint(w, time);
        if (w->dirty || w->frame_requested || w->animated)
          deadline = fmin(deadline, w->frame_clock.due);
      }
      at = &w->next;
    }
    if (!running || (!manual_lifetime && !windows)) break;
    // a frame callback can schedule work on a window already visited
    if (window_work) {
      for (MxWindow *w = windows; w; w = w->next) {
        if (w->closing && !mx_win_prompt_pending(w->token)) deadline = 0;
        else if (!w->closing && w->visible && (w->dirty || w->frame_requested || w->animated))
          deadline = fmin(deadline, w->frame_clock.due);
      }
    }
    if (jobs && jobs->due < deadline) deadline = jobs->due;
    double remaining = fmax(0, deadline - ticks());
    if (prompts) remaining = fmin(remaining, 0.025);
    DWORD delay = isfinite(remaining) ? (DWORD)fmin(MAXDWORD - 1, ceil(remaining * 1000))
                                      : INFINITE;
    HANDLE handles[2];
    DWORD count = 0;
    if (work_event) handles[count++] = work_event;
    if (timer && remaining > 0 && remaining <= 0.05) {
      LARGE_INTEGER due = {.QuadPart = -(LONGLONG)ceil(remaining * 1e7)};
      if (SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) {
        handles[count++] = timer;
        delay = INFINITE;
      }
    }
    DWORD wake = MsgWaitForMultipleObjectsEx(count, count ? handles : NULL, delay,
      QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    if (work_event && wake == WAIT_OBJECT_0 && work_ready) work_ready();
  }
  if (timer) CloseHandle(timer);
  running = false;
  return 1;
}

void mxp_run(void) { (void)mxp_run_loop(0); }

int mxp_client_titlebar_supported(void) { return instance && mx_win_on_ui_thread(); }

int mxp_window_chrome(int token, void *insets) {
  MxWindow *w = mx_win_find(token);
  if (!w || !w->client_titlebar || w->fullscreen) return 0;
  if (insets) *(MxChromeInsets *)insets = (MxChromeInsets){.top = MX_TITLEBAR_HEIGHT};
  LONG style = GetWindowLongW(w->hwnd, GWL_STYLE);
  return MX_CHROME_CLIENT | (style & WS_MINIMIZEBOX ? MX_CHROME_MINIMIZE : 0)
    | (style & WS_MAXIMIZEBOX ? MX_CHROME_MAXIMIZE : 0)
    | (IsZoomed(w->hwnd) ? MX_CHROME_MAXIMIZED : 0);
}

int mxp_window_action(int token, int action) {
  int flags = mxp_window_chrome(token, NULL);
  if (!flags) return 0;
  HWND hwnd = mx_win_find(token)->hwnd;
  if (action == MX_WINDOW_MINIMIZE) return mxp_minimize_window(token);
  if (action == MX_WINDOW_MAXIMIZE && (flags & MX_CHROME_MAXIMIZE))
    return mxp_set_window_mode(token, (flags & MX_CHROME_MAXIMIZED) ? MX_WINDOWED : MX_MAXIMIZED);
  if (action == MX_WINDOW_MENU) return PostMessageW(hwnd, WM_SYSCOMMAND, SC_KEYMENU, VK_SPACE);
  POINT point;
  return action == MX_WINDOW_MOVE && GetCapture() == hwnd && GetCursorPos(&point) &&
    PostMessageW(hwnd, MX_WM_TITLE_MOVE, 0, MAKELPARAM(point.x, point.y));
}
