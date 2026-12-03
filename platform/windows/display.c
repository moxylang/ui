#include "index.h"

#include <math.h>
#include <shellscalingapi.h>
#include <stdlib.h>
#include <wchar.h>

typedef struct {
  void *context;
  MxDisplayEmit emit;
} DisplayRequest;

static void (*displays_changed)(void);

static MxDisplayRect scaled_rect(RECT rect, float scale) {
  return (MxDisplayRect){rect.left / scale, rect.top / scale,
    (rect.right - rect.left) / scale, (rect.bottom - rect.top) / scale};
}

UINT mx_win_monitor_dpi(HMONITOR monitor) {
  UINT dpi_x = 0, dpi_y = 0;
  if (monitor && SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y)) && dpi_x)
    return dpi_x;
  UINT dpi = GetDpiForSystem();
  return dpi ? dpi : 96;
}

static double device_refresh_hz(const WCHAR *device) {
  DEVMODEW mode = {.dmSize = sizeof(mode)};
  if (!EnumDisplaySettingsW(device, ENUM_CURRENT_SETTINGS, &mode) ||
      mode.dmDisplayFrequency <= 1) return 0;
  return mode.dmDisplayFrequency;
}

double mx_win_monitor_hz(HMONITOR monitor) {
  MONITORINFOEXW info = {.cbSize = sizeof(info)};
  return monitor && GetMonitorInfoW(monitor, (MONITORINFO *)&info)
    ? device_refresh_hz(info.szDevice) : 0;
}

static BOOL CALLBACK collect(HMONITOR monitor, HDC dc, LPRECT rect, LPARAM address) {
  (void)dc;
  (void)rect;
  DisplayRequest *request = (DisplayRequest *)address;
  MONITORINFOEXW info = {.cbSize = sizeof(info)};
  if (!GetMonitorInfoW(monitor, (MONITORINFO *)&info)) return TRUE;
  float scale = mx_win_monitor_dpi(monitor) / 96.0f;
  DISPLAY_DEVICEW device = {.cb = sizeof(device)};
  const WCHAR *label = EnumDisplayDevicesW(info.szDevice, 0, &device, 0) && device.DeviceString[0]
    ? device.DeviceString : info.szDevice;
  char *name = mx_win_utf8(label, (int)wcslen(label));
  MxDisplay display = {.id = (uint64_t)(uintptr_t)monitor, .name = name,
    .bounds = scaled_rect(info.rcMonitor, scale), .visible_bounds = scaled_rect(info.rcWork, scale),
    .scale = scale, .primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0,
    .refresh_hz = device_refresh_hz(info.szDevice)};
  request->emit(request->context, &display);
  free(name);
  return TRUE;
}

void mxp_displays(void *context, MxDisplayEmit emit) {
  DisplayRequest request = {context, emit};
  EnumDisplayMonitors(NULL, NULL, collect, (LPARAM)&request);
}

uint64_t mxp_window_display(int token) {
  MxWindow *window = mx_win_find(token);
  return window ? (uint64_t)(uintptr_t)MonitorFromWindow(window->hwnd, MONITOR_DEFAULTTONEAREST) : 0;
}

int mxp_window_placement_supported(void) { return mx_win_on_ui_thread(); }

int mxp_window_geometry(int token, void *geometry) {
  MxWindow *window = mx_win_find(token);
  RECT frame, client;
  if (!window || !geometry || !GetWindowRect(window->hwnd, &frame) ||
      !GetClientRect(window->hwnd, &client)) return 0;
  float scale = window->scale;
  MxChromeInsets insets = {0};
  mxp_window_chrome(token, &insets);
  *(MxWindowGeometry *)geometry = (MxWindowGeometry){.frame = scaled_rect(frame, scale),
    .content_width = fmaxf(0, (client.right - client.left) / scale - insets.left - insets.right),
    .content_height = fmaxf(0, (client.bottom - client.top) / scale - insets.top - insets.bottom), .has_origin = 1};
  return 1;
}

void mxp_watch_displays(void (*changed)(void)) { displays_changed = changed; }

void mx_win_displays_changed(void) { if (displays_changed) displays_changed(); }
