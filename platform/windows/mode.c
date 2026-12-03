#include "index.h"

static int window_mode(MxWindow *window) {
  if (window->fullscreen) return MX_FULLSCREEN;
  return IsZoomed(window->hwnd) ? MX_MAXIMIZED : MX_WINDOWED;
}

static bool change_style(HWND window, LONG style) {
  SetLastError(ERROR_SUCCESS);
  return SetWindowLongW(window, GWL_STYLE, style) != 0 || GetLastError() == ERROR_SUCCESS;
}

static bool fit(HWND window, RECT bounds) {
  return SetWindowPos(window, HWND_TOP, bounds.left, bounds.top,
    bounds.right - bounds.left, bounds.bottom - bounds.top,
    SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED) != 0;
}

static bool monitor_bounds(HWND window, HMONITOR display, RECT *bounds) {
  if (!display) display = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
  MONITORINFO monitor = {.cbSize = sizeof(monitor)};
  if (!GetMonitorInfoW(display, &monitor)) return false;
  *bounds = monitor.rcMonitor;
  return true;
}

bool mx_win_fit_fullscreen(MxWindow *window, HMONITOR target) {
  RECT bounds;
  return monitor_bounds(window->hwnd, target, &bounds) && fit(window->hwnd, bounds);
}

static bool enter_fullscreen(MxWindow *window) {
  HWND hwnd = window->hwnd;
  WINDOWPLACEMENT restore = {.length = sizeof(restore)};
  RECT bounds;
  if (!monitor_bounds(hwnd, NULL, &bounds) || !GetWindowPlacement(hwnd, &restore)) return false;
  LONG style = GetWindowLongW(hwnd, GWL_STYLE);
  if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
  LONG borderless = (style & ~(WS_OVERLAPPEDWINDOW | WS_MAXIMIZE | WS_MINIMIZE)) | WS_POPUP;
  if (!change_style(hwnd, borderless)) return false;
  window->restore = restore;
  window->restore_style = style;
  window->fullscreen = true;
  if (fit(hwnd, bounds)) return true;
  window->fullscreen = false;
  change_style(hwnd, style);
  SetWindowPlacement(hwnd, &restore);
  return false;
}

static bool leave_fullscreen(MxWindow *window, int mode) {
  HWND hwnd = window->hwnd;
  LONG current = GetWindowLongW(hwnd, GWL_STYLE);
  LONG restored = (window->restore_style & ~(WS_MINIMIZE | WS_MAXIMIZE | WS_VISIBLE)) |
    (current & WS_VISIBLE);
  if (!change_style(hwnd, restored)) return false;
  WINDOWPLACEMENT placement = window->restore;
  placement.flags = 0;
  placement.showCmd = mode == MX_MAXIMIZED ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
  window->fullscreen = false;
  if (!SetWindowPlacement(hwnd, &placement)) {
    change_style(hwnd, current);
    window->fullscreen = true;
    mx_win_fit_fullscreen(window, NULL);
    return false;
  }
  SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
    SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  return true;
}

bool mx_win_set_mode(MxWindow *window, int mode) {
  bool accepted = true;
  int current = window_mode(window);
  if (mode == current) {
    if (IsIconic(window->hwnd))
      ShowWindow(window->hwnd, mode == MX_MAXIMIZED ? SW_SHOWMAXIMIZED : SW_RESTORE);
    return true;
  }
  if (mode == MX_FULLSCREEN) accepted = enter_fullscreen(window);
  else if (window->fullscreen) accepted = leave_fullscreen(window, mode);
  else ShowWindow(window->hwnd, mode == MX_MAXIMIZED ? SW_SHOWMAXIMIZED : SW_RESTORE);
  if (window->event) window->event(window->token, MX_GEOMETRY, 0, 0, 0, 0, 0, 0, NULL);
  return accepted;
}

int mxp_window_mode(int token) {
  MxWindow *window = mx_win_find(token);
  return window ? window_mode(window) : MX_WINDOWED;
}

int mxp_window_mode_supported(int token, int mode) {
  return mode >= MX_WINDOWED && mode <= MX_FULLSCREEN && mx_win_find(token) != NULL;
}

int mxp_set_window_mode(int token, int mode) {
  MxWindow *window = mx_win_find(token);
  if (!window || mode < MX_WINDOWED || mode > MX_FULLSCREEN) return 0;
  if (window->initial_mode < 0) return mx_win_set_mode(window, mode);
  window->initial_mode = mode;
  return 1;
}
