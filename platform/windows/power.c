#include "index.h"

#include <powerbase.h>
#include <stdlib.h>
#include <string.h>

static const WCHAR power_class[] = L"MoxyPowerMonitor";
static const GUID power_saving = {0xe00958c0, 0xc213, 0x4ace, {0xac, 0x77, 0xfe, 0xcc, 0xed, 0x2e, 0xee, 0xa5}};
static void (*power_changed)(void);
static void (*sleep_received)(int);
static HWND monitor;
static HPOWERNOTIFY notification;
static HPOWERNOTIFY suspend_notification;
static int current;

static int saver_mode(DWORD enabled) {
  if (enabled == 1) return MX_POWER_LOW;
  return enabled == 0 ? MX_POWER_HIGH : MX_POWER_UNKNOWN;
}

static int read_power(void) {
  SYSTEM_POWER_STATUS power;
  return GetSystemPowerStatus(&power) ? saver_mode(power.SystemStatusFlag) : MX_POWER_UNKNOWN;
}

static LRESULT CALLBACK message(HWND window, UINT kind, WPARAM event, LPARAM data) {
  if (kind == WM_POWERBROADCAST && sleep_received) {
    if (event == PBT_APMSUSPEND || event == PBT_APMRESUMEAUTOMATIC) {
      sleep_received(event == PBT_APMSUSPEND ? MX_WILL_SLEEP : MX_DID_WAKE);
      return TRUE;
    }
  }
  if (kind == WM_POWERBROADCAST && event == PBT_POWERSETTINGCHANGE && data) {
    const POWERBROADCAST_SETTING *change = (const POWERBROADCAST_SETTING *)data;
    if (IsEqualGUID(&change->PowerSetting, &power_saving) && change->DataLength == sizeof(DWORD)) {
      DWORD enabled;
      memcpy(&enabled, change->Data, sizeof(enabled));
      int mode = saver_mode(enabled);
      if (current != mode) {
        current = mode;
        if (power_changed) power_changed();
      }
      return TRUE;
    }
  }
  return DefWindowProcW(window, kind, event, data);
}

static void open_monitor(void) {
  if (monitor) return;
  HINSTANCE instance = GetModuleHandleW(NULL);
  const WNDCLASSW type = {.lpfnWndProc = message, .hInstance = instance, .lpszClassName = power_class};
  if (RegisterClassW(&type) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS)
    monitor = CreateWindowExW(WS_EX_TOOLWINDOW, power_class, NULL, 0, 0, 0, 0, 0, NULL, NULL,
      instance, NULL);
}

static void close_monitor_if_idle(void) {
  if (!monitor || power_changed || sleep_received) return;
  DestroyWindow(monitor);
  monitor = NULL;
}

int mxp_power_mode(void) { return power_changed ? current : read_power(); }

void mxp_watch_power(void (*changed)(void)) {
  if (!mx_win_on_ui_thread()) return;
  bool started = power_changed != NULL;
  power_changed = changed;
  if (!changed) {
    if (notification) UnregisterPowerSettingNotification(notification);
    notification = NULL;
    close_monitor_if_idle();
  } else if (!started) {
    open_monitor();
    if (monitor)
      notification = RegisterPowerSettingNotification(monitor, &power_saving, DEVICE_NOTIFY_WINDOW_HANDLE);
    current = read_power();
  }
}

void mxp_watch_system_sleep(void (*receive)(int)) {
  if (!mx_win_on_ui_thread()) return;
  bool started = sleep_received != NULL;
  sleep_received = receive;
  if (!receive) {
    if (suspend_notification) UnregisterSuspendResumeNotification(suspend_notification);
    suspend_notification = NULL;
    close_monitor_if_idle();
  } else if (!started) {
    open_monitor();
    if (monitor)
      suspend_notification = RegisterSuspendResumeNotification(monitor, DEVICE_NOTIFY_WINDOW_HANDLE);
    receive(monitor ? MX_SLEEP_READY : MX_SLEEP_UNAVAILABLE);
  }
}

typedef struct {
  HANDLE request;
  WCHAR *reason;
} IdleSleepActivity;

void mxp_inhibit_idle_sleep(int request, const char *reason, MxIdleSleepResult complete) {
  IdleSleepActivity *activity = calloc(1, sizeof(*activity));
  if (activity) {
    activity->reason = mx_win_utf16(reason);
    if (activity->reason) {
      REASON_CONTEXT context = {
        .Version = POWER_REQUEST_CONTEXT_VERSION,
        .Flags = POWER_REQUEST_CONTEXT_SIMPLE_STRING,
        .Reason.SimpleReasonString = activity->reason,
      };
      activity->request = PowerCreateRequest(&context);
      if (activity->request != INVALID_HANDLE_VALUE) {
        if (PowerSetRequest(activity->request, PowerRequestSystemRequired)) {
          complete(request, activity, NULL);
          return;
        }
        CloseHandle(activity->request);
      }
    }
    free(activity->reason);
    free(activity);
  }
  complete(request, NULL, "Windows could not create an idle sleep power request.");
}

void mxp_cancel_idle_sleep(int request) { (void)request; }

void mxp_release_idle_sleep(void *handle) {
  IdleSleepActivity *activity = handle;
  if (!activity) return;
  PowerClearRequest(activity->request, PowerRequestSystemRequired);
  CloseHandle(activity->request);
  free(activity->reason);
  free(activity);
}

int mxp_idle_sleep_active(void *handle) { return handle != NULL; }
