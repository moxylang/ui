#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <QuartzCore/CAMetalLayer.h>
#include "../platform/platform.h"
#include <assert.h>
#include <math.h>
#include <string.h>

NSWindow *mx_mac_window(int token);

enum Phase { Initial, Resizing, Animating, Hiding, Hidden, Restoring, Done };
static enum Phase phase;
static bool visible;
static unsigned frames, checkpoint;
static CGSize size;
static double last_frame, hidden_at;

static int power_changes;
static int sleep_events[3];
static int sleep_count;
static int layout_reads;

static void keyboard_layout(const char *id, const char *name) {
  assert(NSThread.isMainThread);
  TISInputSourceRef source = TISCopyCurrentKeyboardLayoutInputSource();
  if (source) {
    NSString *identifier = (__bridge NSString *)TISGetInputSourceProperty(source, kTISPropertyInputSourceID);
    NSString *label = (__bridge NSString *)TISGetInputSourceProperty(source, kTISPropertyLocalizedName);
    assert(id && name && [identifier isEqualToString:@(id)] && [label isEqualToString:@(name)]);
    CFRelease(source);
  } else {
    assert(!id && !name);
  }
  layout_reads++;
}

static void check_keyboard_layout(void) {
  mxp_watch_keyboard_layout(keyboard_layout);
  mxp_watch_keyboard_layout(NULL);
  assert(layout_reads == 1);

  char matched[24], label[24];
  int modifiers = 0;
  assert(mxp_key_equivalent("com.apple.keylayout.German", "[", MX_COMMAND,
    matched, label, sizeof(matched), &modifiers));
  assert(!strcmp(matched, "ö") && !strcmp(label, "ö") && modifiers == MX_COMMAND);
  assert(mxp_key_equivalent("com.apple.keylayout.German", ">", MX_COMMAND,
    matched, label, sizeof(matched), &modifiers));
  assert(!strcmp(matched, ":") && !strcmp(label, ":") && modifiers == (MX_COMMAND | MX_SHIFT));
}

static void power_changed(void) {
  assert(NSThread.isMainThread);
  power_changes++;
}

static void check_power(void) {
  if (@available(macOS 12.0, *)) {
    NSProcessInfo *process = NSProcessInfo.processInfo;
    assert(mxp_power_mode() == (process.lowPowerModeEnabled ? MX_POWER_LOW : MX_POWER_UNKNOWN));
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    mxp_watch_power(power_changed);
    [center postNotificationName:NSProcessInfoPowerStateDidChangeNotification object:process];
    assert(power_changes == 1);
    mxp_watch_power(NULL);
    [center postNotificationName:NSProcessInfoPowerStateDidChangeNotification object:process];
    assert(power_changes == 1);
  }
}

static void sleep_event(int event) {
  assert(NSThread.isMainThread && sleep_count < 3);
  sleep_events[sleep_count++] = event;
}

static void check_sleep(void) {
  NSWorkspace *workspace = NSWorkspace.sharedWorkspace;
  NSNotificationCenter *center = workspace.notificationCenter;
  mxp_watch_system_sleep(sleep_event);
  [center postNotificationName:NSWorkspaceWillSleepNotification object:workspace];
  [center postNotificationName:NSWorkspaceDidWakeNotification object:workspace];
  assert(sleep_count == 3 && sleep_events[0] == MX_SLEEP_READY &&
    sleep_events[1] == MX_WILL_SLEEP && sleep_events[2] == MX_DID_WAKE);
  mxp_watch_system_sleep(NULL);
  [center postNotificationName:NSWorkspaceWillSleepNotification object:workspace];
  assert(sleep_count == 3);
}

static NSVisualEffectView *window_backdrop(NSWindow *window) {
  for (NSView *view in window.contentView.superview.subviews) {
    if ([view isKindOfClass:NSVisualEffectView.class] && NSEqualRects(view.frame, window.contentView.frame))
      return (NSVisualEffectView *)view;
  }
  return nil;
}

static int event(int token, int kind, float x, float y, float dx, float dy,
                 int key, int modifiers, const char *text) {
  (void)x; (void)y; (void)dx; (void)dy; (void)modifiers; (void)text;
  if (token == 1 && kind == MX_VISIBILITY) visible = key != 0;
  return 0;
}

static void draw(int token, void *frame, float width, float height, double time) {
  assert(token == 1 && frame && visible && time > last_frame);
  NSWindow *window = mx_mac_window(token);
  CAMetalLayer *layer = (CAMetalLayer *)window.contentView.layer;
  assert([layer isKindOfClass:CAMetalLayer.class] && layer.device);
  assert(layer.pixelFormat == MTLPixelFormatBGRA8Unorm && layer.framebufferOnly);
  assert(CFEqual(CGColorSpaceGetName(layer.colorspace), kCGColorSpaceSRGB));
  CGFloat scale = window.backingScaleFactor;
  assert(scale > 0 && layer.contentsScale == scale);
  assert(CGSizeEqualToSize(layer.drawableSize, CGSizeMake(round(width * scale), round(height * scale))));
  size = CGSizeMake(width, height);
  last_frame = time;
  frames++;
  mxp_quad(frame, 0, 0, width / 2, height, 0, 0, width, height,
    0xc73240ff, 0xc73240ff, 0, 0, 0, 1, 0);
  mxp_quad(frame, width / 2, 0, width / 2, height, 0, 0, width, height,
    0x2299d9ff, 0x2299d9ff, 0, 0, 0, 1, 0);
}

typedef struct {
  int tokens[2];
  int count;
} WindowStack;

static void stack_token(void *context, int token) {
  WindowStack *stack = context;
  if (stack->count < 2) stack->tokens[stack->count] = token;
  stack->count++;
}

static bool stack_matches(int front, int back) {
  WindowStack stack = {0};
  return mxp_window_stack(&stack, stack_token) &&
    stack.count == (back ? 2 : 1) && stack.tokens[0] == front && stack.tokens[1] == back;
}

static bool check_window_stack(NSWindow *main) {
  MxWindowPlacement hidden = {.initially_hidden = 1};
  if (!mxp_open_placed(2, "Moxy stacking probe", 260, 180, 200, 100,
      &hidden, NULL, event, NULL)) return false;
  NSWindow *probe = mx_mac_window(2);
  probe.level = main.level;
  NSWindow *key = NSApp.keyWindow;
  bool hidden_absent = stack_matches(1, 0);
  [probe orderFrontRegardless];
  bool probe_first = stack_matches(2, 1) && NSApp.keyWindow == key;
  [probe orderWindow:NSWindowBelow relativeTo:main.windowNumber];
  bool main_first = stack_matches(1, 2) && NSApp.keyWindow == key;
  mxp_close(2);
  return hidden_absent && probe_first && main_first && stack_matches(1, 0);
}

static void check(int token) {
  NSWindow *window = mx_mac_window(token);
  switch (phase) {
    case Initial:
      if (frames) {
        assert(CGSizeEqualToSize(size, CGSizeMake(320, 180)));
        if (!check_window_stack(window)) {
          fputs("The AppKit window stack did not match its nonactivating reorder.\n", stderr);
          mxp_quit();
          return;
        }
        assert(mxp_blurred_windows_supported() && mxp_window_background_supported(token, MX_BACKGROUND_BLURRED));
        assert(mxp_set_window_background(token, MX_BACKGROUND_BLURRED));
        assert(!window.opaque && !window.contentView.layer.opaque);
        assert(window_backdrop(window).blendingMode == NSVisualEffectBlendingModeBehindWindow);
        phase = Resizing;
        [window setContentSize:NSMakeSize(420, 240)];
      }
      break;
    case Resizing:
      if (CGSizeEqualToSize(size, CGSizeMake(420, 240))) {
        NSVisualEffectView *backdrop = window_backdrop(window);
        assert(backdrop && mxp_set_window_background(token, MX_BACKGROUND_TRANSPARENT));
        assert(!backdrop.superview && !window.contentView.layer.opaque);
        assert(mxp_set_window_background(token, MX_BACKGROUND_OPAQUE) && window.contentView.layer.opaque);
        checkpoint = frames;
        phase = Animating;
        mxp_animate(token, 1);
      }
      break;
    case Animating:
      if (frames >= checkpoint + 3) {
        phase = Hiding;
        [window orderOut:nil];
      }
      break;
    case Hiding:
      if (!visible) {
        hidden_at = mxp_now();
        checkpoint = frames;
        phase = Hidden;
        mxp_schedule_frame(token);
      }
      break;
    case Hidden:
      if (mxp_now() >= hidden_at + 0.15) {
        assert(!visible && frames == checkpoint);
        mxp_animate(token, 0);
        phase = Restoring;
        mxp_show(token);
      }
      break;
    case Restoring:
      if (visible && frames > checkpoint) {
        phase = Done;
        mxp_close(token);
        mxp_quit();
        return;
      }
      break;
    case Done: return;
  }
  mxp_after(token, 0.025, check);
}

static void timeout(int token) {
  (void)token;
  fprintf(stderr, "Metal window test timed out in phase %d after %u frames\n", phase, frames);
  mxp_quit();
}

int main(void) {
  @autoreleasepool {
    mxp_prepare();
    check_power();
    check_sleep();
    check_keyboard_layout();
    MxWindowPlacement wide = {.initially_hidden = 1, .color_space = MX_COLOR_DISPLAY_P3};
    if (!mxp_window_color_space_supported(MX_COLOR_DISPLAY_P3) ||
        !mxp_open_placed(2, "Moxy Display P3 window", 260, 180, 200, 100, &wide, draw, event, NULL))
      return 1;
    CAMetalLayer *layer = (CAMetalLayer *)mx_mac_window(2).contentView.layer;
    CFStringRef space = layer.colorspace ? CGColorSpaceGetName(layer.colorspace) : NULL;
    bool tagged = space && CFEqual(space, kCGColorSpaceDisplayP3);
    mxp_close(2);
    if (!tagged) {
      fputs("The Metal layer did not adopt Display P3.\n", stderr);
      mxp_shutdown();
      return 1;
    }
    assert(mxp_open(1, "Moxy Metal window", 320, 180, 200, 100, draw, event, NULL));
    NSWindow *window = mx_mac_window(1);
    // Keep the fixture visible even when the terminal running it stays active.
    window.level = NSFloatingWindowLevel;
    [window orderFrontRegardless];
    mxp_after(1, 0, check);
    mxp_after(1, 5, timeout);
    int result = mxp_run_loop(0);
    if (phase != Done) mxp_close(1);
    mxp_shutdown();
    if (!result || phase != Done) return 1;
    puts("Metal window passed sizing, color spaces, backdrops, window order, power, and keyboard layout");
  }
}
