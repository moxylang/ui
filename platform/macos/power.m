#import <AppKit/AppKit.h>
#import "../platform.h"

static void (*power_changed)(void);
static id observer;
static unsigned generation;
static void (*sleep_received)(int);
static id will_sleep, did_wake;
static unsigned sleep_generation;

int mxp_power_mode(void) {
  if (@available(macOS 12.0, *)) {
    if (NSProcessInfo.processInfo.lowPowerModeEnabled) return MX_POWER_LOW;
  }
  return MX_POWER_UNKNOWN;
}

void mxp_watch_power(void (*changed)(void)) {
  if (@available(macOS 12.0, *)) {
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    power_changed = changed;
    if (changed && !observer) {
      unsigned stamp = ++generation;
      observer = [center addObserverForName:NSProcessInfoPowerStateDidChangeNotification
        object:NSProcessInfo.processInfo queue:NSOperationQueue.mainQueue
        usingBlock:^(NSNotification *notification) {
          (void)notification;
          if (stamp == generation && power_changed) power_changed();
        }];
    } else if (!changed && observer) {
      generation++;
      [center removeObserver:observer];
      observer = nil;
    }
  }
}

void mxp_watch_system_sleep(void (*receive)(int)) {
  NSWorkspace *workspace = NSWorkspace.sharedWorkspace;
  NSNotificationCenter *center = workspace.notificationCenter;
  sleep_received = receive;
  if (receive && !will_sleep) {
    unsigned stamp = ++sleep_generation;
    NSOperationQueue *queue = NSOperationQueue.mainQueue;
    will_sleep = [center addObserverForName:NSWorkspaceWillSleepNotification object:workspace
      queue:queue usingBlock:^(NSNotification *notification) {
        (void)notification;
        if (stamp == sleep_generation && sleep_received) sleep_received(MX_WILL_SLEEP);
      }];
    did_wake = [center addObserverForName:NSWorkspaceDidWakeNotification object:workspace
      queue:queue usingBlock:^(NSNotification *notification) {
        (void)notification;
        if (stamp == sleep_generation && sleep_received) sleep_received(MX_DID_WAKE);
      }];
    receive(MX_SLEEP_READY);
  } else if (!receive && will_sleep) {
    sleep_generation++;
    [center removeObserver:will_sleep];
    [center removeObserver:did_wake];
    will_sleep = did_wake = nil;
  }
}

void mxp_inhibit_idle_sleep(int request, const char *reason, MxIdleSleepResult complete) {
  @autoreleasepool {
    NSString *label = reason ? [NSString stringWithUTF8String:reason] : nil;
    id activity = label.length
      ? [NSProcessInfo.processInfo beginActivityWithOptions:NSActivityIdleSystemSleepDisabled reason:label]
      : nil;
    complete(request, (__bridge_retained void *)activity,
      activity ? NULL : "macOS could not begin an idle sleep activity.");
  }
}

void mxp_cancel_idle_sleep(int request) { (void)request; }

void mxp_release_idle_sleep(void *handle) {
  @autoreleasepool {
    if (handle) [NSProcessInfo.processInfo endActivity:CFBridgingRelease(handle)];
  }
}

int mxp_idle_sleep_active(void *handle) { return handle != NULL; }
