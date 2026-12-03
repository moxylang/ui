#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#include "../platform.h"

NSWindow *mx_mac_window(int token);

static id display_observer;

static uint64_t screen_id(NSScreen *screen) {
  return [screen.deviceDescription[@"NSScreenNumber"] unsignedLongLongValue];
}

static double refresh_hz(NSScreen *screen) {
  if (@available(macOS 12.0, *)) {
    if (screen.maximumFramesPerSecond > 0) return screen.maximumFramesPerSecond;
  }
  CGDisplayModeRef mode = CGDisplayCopyDisplayMode((CGDirectDisplayID)screen_id(screen));
  if (!mode) return 0;
  double hz = CGDisplayModeGetRefreshRate(mode);
  CGDisplayModeRelease(mode);
  return hz;
}

static MxDisplayRect logical_rect(NSRect rect, CGFloat top) {
  return (MxDisplayRect){NSMinX(rect), top - NSMaxY(rect), NSWidth(rect), NSHeight(rect)};
}

NSScreen *mx_mac_placement_screen(uint64_t id) {
  for (NSScreen *screen in NSScreen.screens) {
    if (id && screen_id(screen) == id) return screen;
  }
  return NSScreen.screens.firstObject;
}

int mxp_window_placement_supported(void) { return NSScreen.screens.count != 0; }

int mxp_window_geometry(int token, void *geometry) {
  NSWindow *window = mx_mac_window(token);
  if (!window || !geometry) return 0;
  NSSize size = window.contentView.bounds.size;
  MxChromeInsets insets = {0};
  mxp_window_chrome(token, &insets);
  CGFloat top = NSMaxY(NSScreen.screens.firstObject.frame);
  *(MxWindowGeometry *)geometry = (MxWindowGeometry){.frame = logical_rect(window.frame, top),
    .content_width = MAX(0, size.width - insets.left - insets.right),
    .content_height = MAX(0, size.height - insets.top - insets.bottom), .has_origin = 1};
  return 1;
}

void mxp_displays(void *context, MxDisplayEmit emit) {
  @autoreleasepool {
    NSArray<NSScreen *> *screens = NSScreen.screens;
    NSScreen *primary = screens.firstObject;
    CGFloat top = NSMaxY(primary.frame);
    for (NSScreen *screen in screens) {
      MxDisplay display = {.id = screen_id(screen), .name = screen.localizedName.UTF8String,
        .bounds = logical_rect(screen.frame, top),
        .visible_bounds = logical_rect(screen.visibleFrame, top),
        .scale = screen.backingScaleFactor, .primary = screen == primary,
        .refresh_hz = refresh_hz(screen)};
      emit(context, &display);
    }
  }
}

uint64_t mxp_window_display(int token) { return screen_id(mx_mac_window(token).screen); }

void mxp_watch_displays(void (*changed)(void)) {
  NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
  if (display_observer) [center removeObserver:display_observer];
  display_observer = changed ? [center
    addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil
    queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note) {
      (void)note;
      changed();
    }] : nil;
}
