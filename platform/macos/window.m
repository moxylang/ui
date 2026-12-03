#import "renderer.h"
#import "accessibility.h"
#import "drag.h"
#import "menu.h"
#import "fileprompt.h"
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <limits.h>
#include <math.h>

static const MTLPixelFormat window_format = MTLPixelFormatBGRA8Unorm;

@interface MxBackdrop : NSVisualEffectView
@end

@implementation MxBackdrop
- (NSView *)hitTest:(NSPoint)point { (void)point; return nil; }
- (BOOL)isAccessibilityElement { return NO; }
@end

@interface MxView : NSView <NSWindowDelegate, NSTextInputClient, NSDraggingSource>
@property int token;
@property int cursor;
@property MxFrame frameCallback;
@property MxEvent event;
@property MxAccessAction access;
@property MxRenderer *renderer;
@property id colorProfile;
@property NSAttributedString *marked;
@property CGRect imeRect;
@property NSRange imeSelection;
@property NSUInteger imeCaret;
@property NSRange markedSelection;
@property NSRange compositionTarget;
@property BOOL compositionAtSelection;
@property NSRange activeMark;
@property NSString *imeText;
@property MxAxText *imeGeometry;
@property NSString *nextImeText;
@property BOOL nextImeMarked;
@property BOOL framePending;
@property BOOL visible;
@property BOOL transparent;
@property BOOL clientTitlebar;
@property MxBackdrop *backdrop;
@property BOOL wantsAnimation;
@property NSEvent *dragDown;
@property NSDraggingItem *dragPayload;
@property BOOL handlingDrag;
@property BOOL exportingDrag;
@property BOOL fullscreen;
@property BOOL fullscreenTransition;
@property BOOL deferInitialFullscreen;
@property BOOL presented;
@property int requestedMode;
@property id ticker;
@property NSMutableDictionary<NSString *, MxAccessible *> *nodes;
@property NSMutableArray<MxAccessible *> *nextNodes;
@property NSMutableArray<MxAxLine *> *nextTextLines;
@property NSArray<MxAccessible *> *visibleNodes;
@property NSArray<MxAccessible *> *rootNodes;
@property (weak) MxAccessible *focusedNode;
- (void)requestFrame;
- (void)animate:(BOOL)active;
- (void)updateVisibility;
- (void)scheduleMode;
- (void)requestMode:(int)mode;
- (void)discardMarkedText;
- (void)layoutBackdrop;
- (void)hideNativeTitlebar;
@end

static NSMutableDictionary<NSNumber *, NSWindow *> *windows;
NSScreen *mx_mac_placement_screen(uint64_t id);

const char *mxp_backend(void) { return "Metal"; }
int mxp_primary_modifier(void) { return MX_COMMAND; }
double mxp_now(void) { return CACurrentMediaTime(); }
void mxp_shutdown(void) {
  mx_mac_prompts_reset();
  mx_mac_menu_reset();
  windows = nil;
}

NSWindow *mx_mac_window(int token) { return windows[@(token)]; }

int mx_mac_menu_window(void) {
  NSWindow *window = NSApp.keyWindow ?: NSApp.mainWindow;
  MxView *view = (MxView *)window.contentView;
  return [view isKindOfClass:MxView.class] && windows[@(view.token)] == window ? view.token : 0;
}

int mxp_window_stack(void *context, MxWindowEmit emit) {
  if (!NSApp || !emit) return 0;
  if (NSApp.hidden) return 1;
  for (NSWindow *window in NSApp.orderedWindows) {
    MxView *view = (MxView *)window.contentView;
    if ([view isKindOfClass:MxView.class] && windows[@(view.token)] == window &&
        window.visible && !window.miniaturized) emit(context, view.token);
  }
  return 1;
}

static int mx_mark_offset(NSString *text, NSUInteger offset) {
  if (offset > text.length) return -1;
  if (offset > 0 && offset < text.length && CFStringIsSurrogateLowCharacter([text characterAtIndex:offset]))
    offset--;
  NSUInteger length = [[text substringToIndex:offset] lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
  return length <= INT_MAX ? (int)length : -1;
}

static NSRange mx_editor_range(NSString *text, NSRange range) {
  if (!text || range.location > text.length || range.length > text.length - range.location)
    return NSMakeRange(NSNotFound, 0);
  if (range.length) return [text rangeOfComposedCharacterSequencesForRange:range];
  if (range.location < text.length) range.location = [text rangeOfComposedCharacterSequenceAtIndex:range.location].location;
  return range;
}

static NSCursor *frame_resize_cursor(int cursor) {
#if __MAC_OS_X_VERSION_MAX_ALLOWED >= 150000
  if (@available(macOS 15.0, *)) {
    switch (cursor) {
      case MX_CURSOR_W: return [NSCursor columnResizeCursorInDirections:NSHorizontalDirectionsLeft];
      case MX_CURSOR_E: return [NSCursor columnResizeCursorInDirections:NSHorizontalDirectionsRight];
      case MX_CURSOR_N: return [NSCursor rowResizeCursorInDirections:NSVerticalDirectionsUp];
      case MX_CURSOR_S: return [NSCursor rowResizeCursorInDirections:NSVerticalDirectionsDown];
      case MX_CURSOR_NWSE: return [NSCursor frameResizeCursorFromPosition:NSCursorFrameResizePositionTopLeft
        inDirections:NSCursorFrameResizeDirectionsAll];
      case MX_CURSOR_NESW: return [NSCursor frameResizeCursorFromPosition:NSCursorFrameResizePositionTopRight
        inDirections:NSCursorFrameResizeDirectionsAll];
      case MX_CURSOR_EW: case MX_CURSOR_COLUMN: return NSCursor.columnResizeCursor;
      case MX_CURSOR_NS: case MX_CURSOR_ROW: return NSCursor.rowResizeCursor;
    }
  }
#endif
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  switch (cursor) {
    case MX_CURSOR_W: return NSCursor.resizeLeftCursor;
    case MX_CURSOR_E: return NSCursor.resizeRightCursor;
    case MX_CURSOR_N: return NSCursor.resizeUpCursor;
    case MX_CURSOR_S: return NSCursor.resizeDownCursor;
    case MX_CURSOR_EW: case MX_CURSOR_COLUMN: return NSCursor.resizeLeftRightCursor;
    case MX_CURSOR_NS: case MX_CURSOR_ROW: return NSCursor.resizeUpDownCursor;
    default: return NSCursor.crosshairCursor;
  }
#pragma clang diagnostic pop
}

static NSCursor *mx_cursor(int cursor) {
  switch (cursor) {
    case MX_CURSOR_POINTER: return NSCursor.pointingHandCursor;
    case MX_CURSOR_TEXT: return NSCursor.IBeamCursor;
    case MX_CURSOR_CROSSHAIR: return NSCursor.crosshairCursor;
    case MX_CURSOR_OPEN_HAND: return NSCursor.openHandCursor;
    case MX_CURSOR_CLOSED_HAND: return NSCursor.closedHandCursor;
    case MX_CURSOR_W: case MX_CURSOR_E: case MX_CURSOR_EW: case MX_CURSOR_N: case MX_CURSOR_S:
    case MX_CURSOR_NS: case MX_CURSOR_NWSE: case MX_CURSOR_NESW: case MX_CURSOR_COLUMN: case MX_CURSOR_ROW:
      return frame_resize_cursor(cursor);
    case MX_CURSOR_VERTICAL_TEXT: return NSCursor.IBeamCursorForVerticalLayout;
    case MX_CURSOR_FORBIDDEN: return NSCursor.operationNotAllowedCursor;
    case MX_CURSOR_LINK: return NSCursor.dragLinkCursor;
    case MX_CURSOR_COPY: return NSCursor.dragCopyCursor;
    case MX_CURSOR_MENU: return NSCursor.contextualMenuCursor;
    case MX_CURSOR_HIDDEN: {
      static NSCursor *hidden;
      if (!hidden) {
        NSImage *image = [NSImage imageWithSize:NSMakeSize(1, 1) flipped:NO
          drawingHandler:^BOOL(NSRect bounds) { (void)bounds; return YES; }];
        hidden = [[NSCursor alloc] initWithImage:image hotSpot:NSZeroPoint];
      }
      return hidden;
    }
    default: return NSCursor.arrowCursor;
  }
}

static int mx_modifier_flags(NSEventModifierFlags flags) {
  return ((flags & NSEventModifierFlagShift) ? MX_SHIFT : 0)
       | ((flags & NSEventModifierFlagControl) ? MX_CONTROL : 0)
       | ((flags & NSEventModifierFlagOption) ? MX_ALT : 0)
       | ((flags & NSEventModifierFlagCommand) ? MX_COMMAND : 0);
}

static int mx_modifiers(NSEvent *event) { return mx_modifier_flags(event.modifierFlags); }

static int mx_keyboard_flags(NSEventModifierFlags flags) {
  return mx_modifier_flags(flags) | ((flags & NSEventModifierFlagCapsLock) ? MX_CAPS_LOCK : 0)
    | ((flags & NSEventModifierFlagFunction) ? MX_FUNCTION : 0);
}

@implementation MxView

- (void)hideNativeTitlebar {
  if (!self.clientTitlebar) return;
  NSWindow *window = self.window;
  window.titleVisibility = NSWindowTitleHidden;
  window.titlebarAppearsTransparent = YES;
  [window standardWindowButton:NSWindowCloseButton].hidden = YES;
  [window standardWindowButton:NSWindowMiniaturizeButton].hidden = YES;
  [window standardWindowButton:NSWindowZoomButton].hidden = YES;
  [window standardWindowButton:NSWindowDocumentIconButton].hidden = YES;
}

- (void)layoutBackdrop {
  if (!self.backdrop) return;
  if (self.backdrop.superview != self.superview) {
    [self.backdrop removeFromSuperview];
    [self.superview addSubview:self.backdrop positioned:NSWindowBelow relativeTo:self];
  }
  self.backdrop.frame = self.frame;
}

- (void)viewDidMoveToSuperview {
  [super viewDidMoveToSuperview];
  [self layoutBackdrop];
}

- (CALayer *)makeBackingLayer {
  CAMetalLayer *layer = [CAMetalLayer layer];
  layer.device = self.renderer.device;
  layer.pixelFormat = window_format;
  layer.colorspace = (__bridge CGColorSpaceRef)self.colorProfile;
  layer.opaque = !self.transparent;
  layer.framebufferOnly = YES;
  return layer;
}

- (void)requestFrameAfter:(int64_t)delay {
  if (!self.visible || self.ticker || self.framePending) return;
  self.framePending = YES;
  __weak MxView *weak = self;
  dispatch_block_t render = ^{
    MxView *view = weak;
    view.framePending = NO;
    if (!view.ticker) [view renderFrame];
  };
  if (delay) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, delay), dispatch_get_main_queue(), render);
  else dispatch_async(dispatch_get_main_queue(), render);
}

- (void)requestFrame {
  [self requestFrameAfter:0];
}

- (void)renderFrame {
  if (!self.visible || !self.frameCallback) return;
  CGSize logical = self.bounds.size;
  CGFloat scale = self.window.backingScaleFactor;
  CGSize pixels = CGSizeMake(round(logical.width * scale), round(logical.height * scale));
  if (pixels.width < 1 || pixels.height < 1) return;
  CAMetalLayer *layer = (CAMetalLayer *)self.layer;
  if (layer.contentsScale != scale) layer.contentsScale = scale;
  if (!CGSizeEqualToSize(layer.drawableSize, pixels)) layer.drawableSize = pixels;
  if (![self.renderer drawLayer:layer viewport:logical scale:scale token:self.token callback:self.frameCallback])
    [self requestFrameAfter:NSEC_PER_SEC / 60];
}

- (void)tick:(id)sender {
  (void)sender;
  [self renderFrame];
}

- (void)syncTicker {
  BOOL active = self.visible && self.wantsAnimation;
  if (active == (self.ticker != nil)) return;
  if (!active) {
    [self.ticker invalidate];
    self.ticker = nil;
    [self requestFrame];
    return;
  }
  if (@available(macOS 14.0, *)) {
    CADisplayLink *link = [self displayLinkWithTarget:self selector:@selector(tick:)];
    [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    self.ticker = link;
  } else {
    NSTimer *timer = [NSTimer timerWithTimeInterval:1.0 / 60 target:self
                                        selector:@selector(tick:) userInfo:nil repeats:YES];
    [NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
    self.ticker = timer;
  }
}

- (void)animate:(BOOL)active {
  self.wantsAnimation = active;
  [self syncTicker];
}

- (void)updateVisibility {
  NSWindow *window = self.window;
  if (windows[@(self.token)] != window) return;
  BOOL visible = window.isVisible && !window.isMiniaturized &&
    (window.occlusionState & NSWindowOcclusionStateVisible) != 0;
  if (self.visible == visible) return;
  self.visible = visible;
  [self syncTicker];
  if (self.event) self.event(self.token, MX_VISIBILITY, 0, 0, 0, 0, visible, 0, NULL);
  [self requestFrame];
}

- (void)windowDidChangeOcclusionState:(NSNotification *)note {
  (void)note;
  [self updateVisibility];
}

- (void)windowDidMiniaturize:(NSNotification *)note {
  (void)note;
  [self updateVisibility];
}

- (void)windowDidDeminiaturize:(NSNotification *)note {
  (void)note;
  [self updateVisibility];
}

- (BOOL)isFlipped { return YES; }
- (BOOL)mouseDownCanMoveWindow { return !self.clientTitlebar && [super mouseDownCanMoveWindow]; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event; return YES; }
- (BOOL)isAccessibilityElement { return NO; }
- (NSArray *)accessibilityChildren { return self.rootNodes ?: @[]; }
- (id)accessibilityFocusedUIElement { return self.focusedNode; }
- (id)accessibilityHitTest:(NSPoint)point {
  MxAccessible *dialog = self.rootNodes.firstObject;
  if (dialog.role == MX_ROLE_DIALOG && NSPointInRect(point, dialog.accessibilityFrame))
    return [dialog accessibilityHitTest:point];
  return [super accessibilityHitTest:point];
}

- (void)setFrameSize:(NSSize)size {
  BOOL resized = !NSEqualSizes(self.frame.size, size);
  [super setFrameSize:size];
  if (resized) [self requestFrame];
}

- (void)updateTrackingAreas {
  for (NSTrackingArea *area in self.trackingAreas) [self removeTrackingArea:area];
  NSTrackingAreaOptions options = NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved
                                | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect
                                | NSTrackingCursorUpdate;
  NSTrackingArea *area = [[NSTrackingArea alloc] initWithRect:NSZeroRect options:options
                                                       owner:self userInfo:nil];
  [self addTrackingArea:area];
  [super updateTrackingAreas];
}

- (void)cursorUpdate:(NSEvent *)event {
  (void)event;
  [mx_cursor(self.cursor) set];
}

- (void)pointer:(NSEvent *)event kind:(int)kind button:(int)button {
  NSPoint at = [self convertPoint:event.locationInWindow fromView:nil];
  float dx = 0, dy = 0;
  if (kind == MX_SCROLL) {
    float step = event.hasPreciseScrollingDeltas ? 1 : 24;
    dx = event.scrollingDeltaX * step;
    dy = event.scrollingDeltaY * step;
  } else if (kind == MX_DOWN || kind == MX_UP) dx = event.clickCount;
  self.event(self.token, kind, at.x, at.y, dx, dy, button, mx_modifiers(event), NULL);
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
  return [self draggingUpdated:sender];
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)sender {
  return mx_drop_over(self, self.token, self.event, sender);
}

- (void)draggingExited:(id<NSDraggingInfo>)sender {
  (void)sender;
  self.event(self.token, MX_DROP_LEAVE, 0, 0, 0, 0, 0, 0, NULL);
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
  return mx_drop_receive(self, self.token, self.event, sender);
}

- (NSDragOperation)draggingSession:(NSDraggingSession *)session
    sourceOperationMaskForDraggingContext:(NSDraggingContext)context {
  (void)session; (void)context;
  return NSDragOperationCopy;
}

- (void)draggingSession:(NSDraggingSession *)session endedAtPoint:(NSPoint)screen
    operation:(NSDragOperation)operation {
  (void)session; (void)screen; (void)operation;
  self.exportingDrag = NO;
  if (windows[@(self.token)].contentView == self)
    self.event(self.token, MX_LEAVE, 0, 0, 0, 0, 0, 0, NULL);
}

- (void)mouseEntered:(NSEvent *)event {
  [self pointer:event kind:MX_MOVE button:(NSEvent.pressedMouseButtons & 1) ? 1 : 0];
}
- (void)mouseMoved:(NSEvent *)event { [self pointer:event kind:MX_MOVE button:0]; }
- (void)mouseDragged:(NSEvent *)event {
  self.handlingDrag = YES;
  [self pointer:event kind:MX_MOVE button:1];
  self.handlingDrag = NO;
  NSDraggingItem *item = self.dragPayload;
  if (!item) return;
  NSEvent *down = self.dragDown;
  self.dragPayload = nil;
  self.dragDown = nil;
  if (!down || windows[@(self.token)].contentView != self) return;
  // AppKit can pump more events. Enter it after returning from the Moxy callback.
  self.exportingDrag = YES;
  if (![self beginDraggingSessionWithItems:@[item] event:down source:self]) self.exportingDrag = NO;
}
- (void)rightMouseDragged:(NSEvent *)event { [self pointer:event kind:MX_MOVE button:2]; }
- (void)mouseExited:(NSEvent *)event { [self pointer:event kind:MX_LEAVE button:0]; }
- (void)mouseDown:(NSEvent *)event {
  self.dragDown = event;
  [self.window makeFirstResponder:self];
  [self pointer:event kind:MX_DOWN button:1];
}
- (void)mouseUp:(NSEvent *)event {
  self.dragDown = nil;
  self.dragPayload = nil;
  [self pointer:event kind:MX_UP button:1];
}
- (void)rightMouseDown:(NSEvent *)event { [self pointer:event kind:MX_DOWN button:2]; }
- (void)rightMouseUp:(NSEvent *)event { [self pointer:event kind:MX_UP button:2]; }
- (void)otherMouseDown:(NSEvent *)event { [self pointer:event kind:MX_DOWN button:3]; }
- (void)otherMouseUp:(NSEvent *)event { [self pointer:event kind:MX_UP button:3]; }
- (void)scrollWheel:(NSEvent *)event { [self pointer:event kind:MX_SCROLL button:0]; }

- (void)keyDown:(NSEvent *)event {
  int key = event.keyCode == 76 ? MX_KEY_RETURN : event.keyCode;
  int result = self.event(self.token, MX_KEY, 0, 0, event.isARepeat, 0, key, mx_modifiers(event),
                          event.charactersIgnoringModifiers.UTF8String);
  if (result != MX_KEY_HANDLED) {
    [self interpretKeyEvents:@[event]];
  }
}

- (void)keyUp:(NSEvent *)event {
  int key = event.keyCode == 76 ? MX_KEY_RETURN : event.keyCode;
  if (!self.event(self.token, MX_KEY_RELEASE, 0, 0, 0, 0, key, mx_modifiers(event),
                  event.charactersIgnoringModifiers.UTF8String)) [super keyUp:event];
}

- (void)flagsChanged:(NSEvent *)event {
  self.event(self.token, MX_MODIFIERS_CHANGED, 0, 0, 0, 0, 0,
    mx_keyboard_flags(event.modifierFlags), NULL);
  [super flagsChanged:event];
}

- (BOOL)performKeyEquivalent:(NSEvent *)event {
  if (!(event.modifierFlags & NSEventModifierFlagCommand)) return NO;
  return self.event(self.token, MX_KEY, 0, 0, event.isARepeat, 0, event.keyCode, mx_modifiers(event),
                    event.charactersIgnoringModifiers.UTF8String) != MX_KEY_UNHANDLED;
}

- (void)windowDidBecomeKey:(NSNotification *)note {
  (void)note;
  [self.window makeFirstResponder:self];
  self.event(self.token, MX_FOCUS, 0, 0, 0, 0, 0, mx_keyboard_flags(NSEvent.modifierFlags), NULL);
  if (self.deferInitialFullscreen) [self scheduleMode];
}

- (void)windowDidResignKey:(NSNotification *)note {
  (void)note;
  self.dragDown = nil;
  self.dragPayload = nil;
  [self discardMarkedText];
  self.event(self.token, MX_BLUR, 0, 0, 0, 0, 0, 0, NULL);
}

- (void)windowDidChangeBackingProperties:(NSNotification *)note {
  (void)note;
  [self requestFrame];
}

- (void)geometryChanged {
  if (self.event) self.event(self.token, MX_GEOMETRY, 0, 0, 0, 0, 0, 0, NULL);
}

- (void)applyRequestedMode {
  NSWindow *window = self.window;
  if (!window || windows[@(self.token)] != window || !self.presented ||
      self.fullscreenTransition || self.requestedMode < 0) return;
  int mode = self.requestedMode;
  if (self.deferInitialFullscreen && !window.isKeyWindow) return;
  self.deferInitialFullscreen = NO;
  if (self.fullscreen != (mode == MX_FULLSCREEN)) {
    self.fullscreenTransition = YES;
    [window toggleFullScreen:nil];
    return;
  }
  self.requestedMode = -1;
  if (!self.fullscreen && (window.styleMask & NSWindowStyleMaskResizable) &&
      window.isZoomed != (mode == MX_MAXIMIZED)) [window zoom:nil];
  [self geometryChanged];
}

- (void)scheduleMode {
  __weak MxView *view = self;
  dispatch_async(dispatch_get_main_queue(), ^{ [view applyRequestedMode]; });
}

- (void)requestMode:(int)mode {
  self.deferInitialFullscreen = NO;
  self.requestedMode = mode;
  [self scheduleMode];
}

- (void)windowWillEnterFullScreen:(NSNotification *)note {
  (void)note;
  self.fullscreenTransition = YES;
}

- (void)windowWillExitFullScreen:(NSNotification *)note {
  (void)note;
  self.fullscreenTransition = YES;
}

- (void)fullscreenFinished:(BOOL)fullscreen {
  self.fullscreen = fullscreen;
  self.fullscreenTransition = NO;
  [self hideNativeTitlebar];
  [self geometryChanged];
  if (self.requestedMode >= 0) [self scheduleMode];
}

- (void)windowDidEnterFullScreen:(NSNotification *)note {
  (void)note;
  [self fullscreenFinished:YES];
}

- (void)windowDidExitFullScreen:(NSNotification *)note {
  (void)note;
  [self fullscreenFinished:NO];
}

- (void)windowDidFailToEnterFullScreen:(NSWindow *)window {
  (void)window;
  self.requestedMode = -1;
  [self fullscreenFinished:NO];
}

- (void)windowDidFailToExitFullScreen:(NSWindow *)window {
  (void)window;
  self.requestedMode = -1;
  [self fullscreenFinished:YES];
}

- (void)windowDidChangeScreen:(NSNotification *)note {
  (void)note;
  [self geometryChanged];
}

- (void)windowDidMove:(NSNotification *)note {
  (void)note;
  [self geometryChanged];
}

- (void)windowDidResize:(NSNotification *)note {
  (void)note;
  [self layoutBackdrop];
  [self geometryChanged];
}

- (BOOL)windowShouldClose:(NSWindow *)window {
  (void)window;
  return !self.event || self.event(self.token, MX_CLOSE_REQUEST, 0, 0, 0, 0, 0, 0, NULL) >= 0;
}

- (void)windowWillClose:(NSNotification *)note {
  (void)note;
  int token = self.token;
  self.dragDown = nil;
  self.dragPayload = nil;
  [self.backdrop removeFromSuperview];
  self.backdrop = nil;
  self.visible = NO;
  [self animate:NO];
  self.event(token, MX_CLOSE, 0, 0, 0, 0, 0, 0, NULL);
  [windows removeObjectForKey:@(token)];
}

- (void)insertText:(id)text replacementRange:(NSRange)range {
  NSString *content = [text isKindOfClass:[NSAttributedString class]] ? [text string] : text;
  if (self.marked.length) {
    // A commit replaces the active mark. Earlier pieces of the preview stay in the same edit.
    content = [self.marked.string stringByReplacingCharactersInRange:self.activeMark withString:content];
  } else if (range.location != NSNotFound) {
    NSRange target = mx_editor_range(self.imeText, range);
    int from = mx_mark_offset(self.imeText, target.location);
    int to = mx_mark_offset(self.imeText, NSMaxRange(target));
    if (from < 0 || to < 0) return;
    self.imeGeometry = nil;
    self.event(self.token, MX_EDIT_TEXT, 0, 0, 0, 0, from, to, content.UTF8String);
    return;
  }
  self.marked = nil;
  self.imeGeometry = nil;
  self.event(self.token, MX_TEXT, 0, 0, 0, 0, 0, 0, content.UTF8String);
}

- (void)doCommandBySelector:(SEL)selector { (void)selector; }

- (void)setMarkedText:(id)text selectedRange:(NSRange)selected replacementRange:(NSRange)range {
  NSAttributedString *added = [text isKindOfClass:[NSAttributedString class]]
    ? text : [[NSAttributedString alloc] initWithString:text];
  NSRange target = self.imeSelection;
  BOOL atSelection = range.location == NSNotFound;
  NSRange active = NSMakeRange(0, added.length);
  NSAttributedString *overlay = added;
  if (self.marked.length) {
    target = self.compositionTarget;
    atSelection = self.compositionAtSelection;
    NSRange part = self.activeMark;
    if (range.location != NSNotFound) {
      if (range.location > self.marked.length - part.location) return;
      part = mx_editor_range(self.marked.string, NSMakeRange(part.location + range.location, range.length));
      if (part.location == NSNotFound) return;
    }
    NSMutableAttributedString *updated = [self.marked mutableCopy];
    [updated replaceCharactersInRange:part withAttributedString:added];
    overlay = updated;
    active.location = part.location;
  } else if (range.location != NSNotFound) {
    target = mx_editor_range(self.imeText, range);
  }
  if (target.location == NSNotFound || !self.imeText) return;
  if (!overlay.length) { [self discardMarkedText]; return; }

  NSRange selectedPart = mx_editor_range(added.string, selected);
  if (selectedPart.location == NSNotFound) selectedPart = NSMakeRange(added.length, 0);
  NSRange selection = NSMakeRange(active.location + selectedPart.location, selectedPart.length);
  NSString *value = overlay.string;
  MxMarkEdit edit = {value.UTF8String,
    atSelection ? -1 : mx_mark_offset(self.imeText, target.location),
    atSelection ? -1 : mx_mark_offset(self.imeText, NSMaxRange(target)),
    mx_mark_offset(value, selection.location), mx_mark_offset(value, NSMaxRange(selection)),
    mx_mark_offset(value, active.location), mx_mark_offset(value, NSMaxRange(active))};
  if ((!atSelection && (edit.replace_start < 0 || edit.replace_end < 0)) ||
      edit.select_start < 0 || edit.select_end < 0 ||
      edit.mark_start < 0 || edit.mark_end < 0) return;
  self.imeGeometry = nil;
  self.event(self.token, MX_REPLACE_MARK, 0, 0, 0, 0, 0, 0, (const char *)&edit);
  self.marked = overlay;
  self.compositionTarget = atSelection ? self.imeSelection : target;
  self.compositionAtSelection = atSelection;
  self.activeMark = active;
  self.markedSelection = selection;
  if (!active.length) [self unmarkText];
}

- (void)unmarkText {
  if (!self.marked) return;
  NSString *content = self.marked.string;
  self.marked = nil;
  self.imeGeometry = nil;
  self.event(self.token, MX_TEXT, 0, 0, 0, 0, 0, 0, content.UTF8String);
}

- (void)discardMarkedText {
  if (!self.marked) return;
  self.marked = nil;
  self.imeGeometry = nil;
  self.event(self.token, MX_MARK, 0, 0, 0, 0, -1, -1, "");
}

- (BOOL)hasMarkedText { return self.marked.length > 0 && self.activeMark.length > 0; }
- (NSRange)markedRange {
  return self.hasMarkedText ? NSMakeRange(self.compositionTarget.location + self.activeMark.location,
    self.activeMark.length) : NSMakeRange(NSNotFound, 0);
}
- (NSRange)selectedRange {
  if (!self.imeText) return NSMakeRange(NSNotFound, 0);
  if (!self.marked.length) return self.imeSelection;
  NSUInteger start = MIN(self.markedSelection.location, self.marked.length);
  NSUInteger length = MIN(self.markedSelection.length, self.marked.length - start);
  return NSMakeRange(self.compositionTarget.location + start, length);
}
- (NSArray<NSAttributedStringKey> *)validAttributesForMarkedText { return @[]; }

- (NSAttributedString *)attributedSubstringForProposedRange:(NSRange)range
                                               actualRange:(NSRangePointer)actual {
  if (actual) *actual = NSMakeRange(NSNotFound, 0);
  if (!self.imeText) return nil;
  NSMutableAttributedString *text = [[NSMutableAttributedString alloc] initWithString:self.imeText];
  if (self.marked.length && NSMaxRange(self.compositionTarget) <= text.length) {
    [text replaceCharactersInRange:self.compositionTarget withAttributedString:self.marked];
  }
  if (!range.length || range.location >= text.length) return nil;
  NSRange clipped = NSMakeRange(range.location, MIN(range.length, text.length - range.location));
  NSRange value = [text.string rangeOfComposedCharacterSequencesForRange:clipped];
  if (actual) *actual = value;
  return [text attributedSubstringFromRange:value];
}

- (NSUInteger)characterIndexForPoint:(NSPoint)point {
  if (!self.window || !self.imeGeometry) return NSNotFound;
  NSPoint local = [self convertPoint:[self.window convertPointFromScreen:point] fromView:nil];
  return [self.imeGeometry rangeAtPoint:local].location;
}

- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actual {
  if (actual) *actual = NSMakeRange(NSNotFound, 0);
  if (!self.window || !self.imeText) return NSZeroRect;
  NSRange selection = self.selectedRange;
  if (selection.location == NSNotFound) return NSZeroRect;
  NSUInteger insertion = self.marked.length ? NSMaxRange(selection) : self.imeCaret;
  if (range.location == NSNotFound) range = NSMakeRange(insertion, 0);
  NSRange covered;
  CGRect box;
  if (self.imeGeometry) {
    box = [self.imeGeometry firstFrameForRange:range upstream:range.location == insertion
      actualRange:&covered];
  } else {
    box = self.imeRect;
    covered = NSMakeRange(insertion, 0);
  }
  if (CGRectIsEmpty(box)) return NSZeroRect;
  if (actual) *actual = covered;
  NSRect screen = [self.window convertRectToScreen:[self convertRect:box toView:nil]];
  if (!covered.length) screen.size.width = 0;
  return screen;
}
@end

void mxp_prepare(void) {
  [NSApplication sharedApplication];
  windows = [NSMutableDictionary new];
  [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
  mxp_menu_end(mxp_menu_begin(), 0, NULL, 1);
  [NSApp finishLaunching];
}

int mxp_run_loop(int manual_lifetime) {
  (void)manual_lifetime;
  if (!NSApp) return 0;
  if (@available(macOS 14.0, *)) [NSApp activate];
  else [NSApp activateIgnoringOtherApps:YES];
  [NSApp run];
  return 1;
}

void mxp_run(void) { (void)mxp_run_loop(0); }

void mxp_quit(void) {
  [NSApp stop:nil];
  NSEvent *wake = [NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint
    modifierFlags:0 timestamp:0 windowNumber:0 context:nil subtype:0 data1:0 data2:0];
  [NSApp postEvent:wake atStart:YES];
}

int mxp_client_titlebar_supported(void) { return 1; }

int mxp_window_color_space_supported(int color_space) {
  return color_space == MX_COLOR_SRGB || color_space == MX_COLOR_DISPLAY_P3;
}

int mxp_window_chrome(int token, void *insets) {
  NSWindow *window = windows[@(token)];
  MxView *view = (MxView *)window.contentView;
  if (!view.clientTitlebar || view.fullscreen) return 0;
  if (insets) *(MxChromeInsets *)insets = (MxChromeInsets){.top = MX_TITLEBAR_HEIGHT};
  int flags = MX_CHROME_CLIENT | MX_CHROME_MINIMIZE;
  if (window.styleMask & NSWindowStyleMaskResizable)
    flags |= MX_CHROME_MAXIMIZE | (window.isZoomed ? MX_CHROME_MAXIMIZED : 0);
  return flags;
}

int mxp_window_action(int token, int action) {
  int flags = mxp_window_chrome(token, NULL);
  if (!flags) return 0;
  NSWindow *window = windows[@(token)];
  MxView *view = (MxView *)window.contentView;
  if (action == MX_WINDOW_MINIMIZE) return mxp_minimize_window(token);
  if (action == MX_WINDOW_MAXIMIZE && (flags & MX_CHROME_MAXIMIZE))
    return mxp_set_window_mode(token, (flags & MX_CHROME_MAXIMIZED) ? MX_WINDOWED : MX_MAXIMIZED);
  NSEvent *event = view.dragDown;
  if (action != MX_WINDOW_MOVE || !event || event != NSApp.currentEvent) return 0;
  view.dragDown = nil;
  dispatch_async(dispatch_get_main_queue(), ^{
    if (windows[@(token)] == window && (NSEvent.pressedMouseButtons & 1))
      [window performWindowDragWithEvent:event];
  });
  return 1;
}

static void size_client_window(NSWindow *window, double width, double height) {
  NSSize current = window.contentView.bounds.size;
  NSRect frame = window.frame;
  double change = height - current.height;
  frame.size.width += width - current.width;
  frame.size.height += change;
  frame.origin.y -= change;
  [window setFrame:frame display:window.visible];
}

static void present_window(NSWindow *window, BOOL activate) {
  MxView *view = (MxView *)window.contentView;
  view.presented = YES;
  if (activate) {
    if (window.miniaturized) [window deminiaturize:nil];
    [window makeKeyAndOrderFront:nil];
  } else {
    [window orderFront:nil];
  }
  [view updateVisibility];
  if (view.requestedMode >= 0) [view scheduleMode];
  [view requestFrame];
}

int mxp_unfocused_windows_supported(void) { return 1; }
int mxp_transparent_windows_supported(void) { return 1; }
int mxp_blurred_windows_supported(void) { return 1; }

int mxp_window_background_supported(int token, int background) {
  return windows[@(token)] &&
    (background == MX_BACKGROUND_OPAQUE || background == MX_BACKGROUND_TRANSPARENT ||
      background == MX_BACKGROUND_BLURRED);
}

int mxp_set_window_background(int token, int background) {
  if (!mxp_window_background_supported(token, background)) return 0;
  NSWindow *window = windows[@(token)];
  MxView *view = (MxView *)window.contentView;
  if (background == MX_BACKGROUND_BLURRED) {
    if (!view.backdrop) {
      MxBackdrop *backdrop = [[MxBackdrop alloc] initWithFrame:view.frame];
      backdrop.material = NSVisualEffectMaterialUnderWindowBackground;
      backdrop.blendingMode = NSVisualEffectBlendingModeBehindWindow;
      backdrop.state = NSVisualEffectStateActive;
      view.backdrop = backdrop;
      [view layoutBackdrop];
    }
  } else if (view.backdrop) {
    [view.backdrop removeFromSuperview];
    view.backdrop = nil;
  }
  BOOL transparent = background != MX_BACKGROUND_OPAQUE;
  view.transparent = transparent;
  view.layer.opaque = !transparent;
  window.opaque = !transparent;
  // keep the native shadow attached to a nonzero window background
  window.backgroundColor = transparent ? [NSColor colorWithSRGBRed:0 green:0 blue:0 alpha:0.0001]
    : [NSColor windowBackgroundColor];
  [window invalidateShadow];
  [view requestFrame];
  return 1;
}

int mxp_open_placed(int token, const char *title, float width, float height, float min_width,
                    float min_height, const void *raw_placement, MxFrame draw, MxEvent event,
                    MxAccessAction access) {
  const MxWindowPlacement *placement = raw_placement;
  if (placement && (placement->background < MX_BACKGROUND_OPAQUE ||
      placement->background > MX_BACKGROUND_BLURRED)) return 0;
  int color_space = placement ? placement->color_space : MX_COLOR_SRGB;
  id profile = CFBridgingRelease(mx_metal_color_space(color_space));
  if (!profile) return 0;
  id<MTLDevice> device = MTLCreateSystemDefaultDevice();
  if (!device) {
    fputs("Moxy UI requires a Metal device.\n", stderr);
    return 0;
  }
  NSRect rect = NSMakeRect(0, 0, width, height);
  MxView *view = [[MxView alloc] initWithFrame:rect];
  view.clientTitlebar = placement && placement->client_titlebar;
  view.renderer = [[MxRenderer alloc] initWithDevice:device format:window_format];
  if (!view.renderer) return 0;
  view.colorProfile = profile;
  view.renderer.displayP3 = color_space == MX_COLOR_DISPLAY_P3;
  view.wantsLayer = YES;
  view.token = token;
  view.requestedMode = -1;
  view.frameCallback = draw;
  view.event = event;
  view.access = access;
  view.nodes = [NSMutableDictionary new];
  view.nextNodes = [NSMutableArray new];
  [view registerForDraggedTypes:@[NSPasteboardTypeFileURL, NSPasteboardTypeString]];
  NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                          | NSWindowStyleMaskMiniaturizable;
  if (!placement || !placement->fixed_size) style |= NSWindowStyleMaskResizable;
  if (view.clientTitlebar) style |= NSWindowStyleMaskFullSizeContentView;
  NSWindow *window = [[NSWindow alloc] initWithContentRect:rect styleMask:style
                                                   backing:NSBackingStoreBuffered defer:NO];
  window.releasedWhenClosed = NO;
  window.title = [NSString stringWithUTF8String:title ?: "Moxy"];
  window.contentView = view;
  if (view.clientTitlebar) {
    [view hideNativeTitlebar];
    NSSize current = view.bounds.size;
    window.minSize = NSMakeSize(min_width + NSWidth(window.frame) - current.width,
      min_height + MX_TITLEBAR_HEIGHT + NSHeight(window.frame) - current.height);
    size_client_window(window, MAX(width, min_width), MAX(height, min_height) + MX_TITLEBAR_HEIGHT);
  } else window.contentMinSize = NSMakeSize(min_width, min_height);
  window.collectionBehavior |= NSWindowCollectionBehaviorFullScreenPrimary;
  window.delegate = view;
  window.acceptsMouseMovedEvents = YES;
  windows[@(token)] = window;
  if (placement && placement->background != MX_BACKGROUND_OPAQUE)
    mxp_set_window_background(token, placement->background);
  NSScreen *screen = placement && (placement->display_id || placement->has_origin)
    ? mx_mac_placement_screen(placement->display_id) : nil;
  if (screen) {
    NSRect frame = window.frame, work = screen.visibleFrame;
    float x = mx_window_offset(NSWidth(work), NSWidth(frame), placement->x, placement->has_origin);
    float y = mx_window_offset(NSHeight(work), NSHeight(frame), placement->y, placement->has_origin);
    frame.origin = NSMakePoint(NSMinX(work) + x, NSMaxY(work) - NSHeight(frame) - y);
    [window setFrame:frame display:NO];
  } else {
    [window center];
  }
  [window makeFirstResponder:view];
  if (placement && placement->mode != MX_WINDOWED && mxp_window_mode_supported(token, placement->mode))
    view.requestedMode = placement->mode;
  if (!placement || !placement->initially_hidden) {
    BOOL activate = !placement || !placement->initially_unfocused;
    // entering a fullscreen space would focus the new window
    view.deferInitialFullscreen = !activate && view.requestedMode == MX_FULLSCREEN;
    present_window(window, activate);
  }
  return 1;
}

int mxp_open(int token, const char *title, float width, float height, float min_width,
             float min_height, MxFrame draw, MxEvent event, MxAccessAction access) {
  return mxp_open_placed(token, title, width, height, min_width, min_height, NULL, draw, event, access);
}

void mxp_close(int token) { [windows[@(token)] close]; }

void mxp_show(int token) {
  NSWindow *window = windows[@(token)];
  if (window) present_window(window, YES);
}

int mxp_window_minimize_supported(int token) {
  NSWindow *window = windows[@(token)];
  MxView *view = (MxView *)window.contentView;
  return view.presented && !view.fullscreen && !view.fullscreenTransition &&
    (window.styleMask & NSWindowStyleMaskMiniaturizable) != 0;
}

int mxp_minimize_window(int token) {
  if (!mxp_window_minimize_supported(token)) return 0;
  NSWindow *window = windows[@(token)];
  if (!window.miniaturized) [window miniaturize:nil];
  return 1;
}

int mxp_window_mode(int token) {
  NSWindow *window = windows[@(token)];
  MxView *view = (MxView *)window.contentView;
  if (view.fullscreen) return MX_FULLSCREEN;
  return (window.styleMask & NSWindowStyleMaskResizable) && window.isZoomed ? MX_MAXIMIZED : MX_WINDOWED;
}

int mxp_window_mode_supported(int token, int mode) {
  NSWindow *window = windows[@(token)];
  return window && mode >= MX_WINDOWED && mode <= MX_FULLSCREEN &&
    (mode != MX_MAXIMIZED || (window.styleMask & NSWindowStyleMaskResizable));
}

int mxp_set_window_mode(int token, int mode) {
  if (!mxp_window_mode_supported(token, mode)) return 0;
  [(MxView *)windows[@(token)].contentView requestMode:mode];
  return 1;
}

int mxp_resize_window(int token, float width, float height) {
  NSWindow *window = windows[@(token)];
  if (!window) return 0;
  if (mxp_window_chrome(token, NULL)) size_client_window(window, width, height + MX_TITLEBAR_HEIGHT);
  else [window setContentSize:NSMakeSize(width, height)];
  return 1;
}

int mxp_set_window_title(int token, const char *title) {
  NSWindow *window = windows[@(token)];
  if (!window || !title) return 0;
  NSString *name = [NSString stringWithUTF8String:title];
  if (!name) return 0;
  window.title = name;
  return 1;
}

void mxp_redraw(int token) { [(MxView *)windows[@(token)].contentView requestFrame]; }
void mxp_schedule_frame(int token) { mxp_redraw(token); }

void mxp_animate(int token, int active) {
  [(MxView *)windows[@(token)].contentView animate:active];
}

void mxp_cursor(int token, int cursor) {
  NSWindow *window = windows[@(token)];
  MxView *view = (MxView *)window.contentView;
  if (view.cursor == cursor) return;
  view.cursor = cursor;
  if (window.isKeyWindow) [mx_cursor(cursor) set];
}

void mxp_clipboard_write(const char *text) {
  NSPasteboard *board = NSPasteboard.generalPasteboard;
  [board clearContents];
  NSString *value = text ? [NSString stringWithUTF8String:text] : @"";
  if (value) [board setString:value forType:NSPasteboardTypeString];
}

const char *mxp_clipboard_read(void) {
  static NSString *value;
  value = [NSPasteboard.generalPasteboard stringForType:NSPasteboardTypeString];
  return value.UTF8String;
}

void mxp_after(int token, double seconds, void (*run)(int)) {
  int64_t delay = seconds > 0 ? MIN(seconds, 365 * 86400.0) * NSEC_PER_SEC : 0;
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, delay), dispatch_get_main_queue(), ^{
    run(token);
  });
}

static void (*work_ready)(void);

int mxp_watch_work(void (*ready)(void)) {
  work_ready = ready;
  return 1;
}

void mxp_wake(void) {
  dispatch_async(dispatch_get_main_queue(), ^{
    if (work_ready) work_ready();
  });
}

static MxView *mx_view(int token) { return (MxView *)windows[@(token)].contentView; }

int mxp_drag_supported(void) { return NSThread.isMainThread && windows != nil; }

int mxp_drag_export(int token, const char *text, const char *file) {
  if (!mxp_drag_supported()) return 0;
  MxView *view = mx_view(token);
  if (!view.handlingDrag || view.exportingDrag || !view.dragDown || view.dragPayload) return 0;
  view.dragPayload = mx_drag_item(view, view.dragDown, text, file);
  return view.dragPayload != nil;
}

void mxp_ime_enable(int token, int active) {
  (void)active;
  MxView *view = mx_view(token);
  view.marked = nil;
  view.imeText = nil;
  view.imeGeometry = nil;
  view.imeRect = CGRectNull;
  view.imeSelection = NSMakeRange(NSNotFound, 0);
}

static NSUInteger mx_prefix_length(const char *text, long byte) {
  NSUInteger length = byte > 0 ? MIN((NSUInteger)byte, strlen(text)) : 0;
  return [[[NSString alloc] initWithBytes:text length:length encoding:NSUTF8StringEncoding] length];
}

static void mx_ime_text(MxView *view, const char *text, long start, long end) {
  view.imeText = text ? [NSString stringWithUTF8String:text] : nil;
  if (!view.imeText) return;
  NSUInteger first = mx_prefix_length(text, MIN(start, end));
  NSUInteger last = mx_prefix_length(text, MAX(start, end));
  view.imeSelection = NSMakeRange(first, last >= first ? last - first : 0);
  view.imeCaret = end < start ? first : last;
}

void mxp_ime_update(int token, const char *text, long start, long end, int marked) {
  MxView *view = mx_view(token);
  if (!marked) view.marked = nil;
  view.imeGeometry = nil;
  mx_ime_text(view, text, start, end);
}

void mxp_ime_anchor(int token, float x, float y, float height, const char *text, long start, long end) {
  MxView *view = mx_view(token);
  mx_ime_text(view, text, start, end);
  view.imeRect = CGRectMake(x, y, 1, height);
}

void mxp_ime_layout(int token, const char *display, int marked) {
  MxView *view = mx_view(token);
  view.nextImeText = display ? [NSString stringWithUTF8String:display] : nil;
  view.nextImeMarked = marked != 0;
}

void mxp_access_begin(int token) {
  MxView *view = mx_view(token);
  [view.nextNodes removeAllObjects];
  view.nextTextLines = nil;
  view.imeText = nil;
  view.imeGeometry = nil;
  view.nextImeText = nil;
}

int mxp_access_text_geometry(int token) { return mx_view(token) != nil; }

void mxp_access_text_line(int token, long start, long end, long next, float x, float y, float height,
    float cx, float cy, float cw, float ch, int upstream, const char *text, void *shape) {
  MxView *view = mx_view(token);
  if (!view) return;
  if (!view.nextTextLines) view.nextTextLines = [NSMutableArray array];
  CGRect frame = CGRectMake(x, y, 0, height), clip = CGRectMake(cx, cy, cw, ch);
  [view.nextTextLines addObject:mx_mac_ax_line(start, end, next, frame, clip, upstream, text, shape)];
}

void mxp_access_add(int token, const char *id, const char *parent, int role, const char *label,
  const char *value, float x, float y, float w, float h, int focused, int focusable,
  int disabled, long anchor, long caret) {
  MxView *view = mx_view(token);
  NSArray<MxAxLine *> *lines = view.nextTextLines;
  view.nextTextLines = nil;
  NSString *imeText = view.nextImeText;
  view.nextImeText = nil;
  BOOL imeMarked = imeText && view.nextImeMarked;
  if (!view || !id) return;
  NSString *key = [NSString stringWithUTF8String:id];
  if (!key.length) return;
  MxAccessible *node = view.nodes[key];
  if (!node) {
    node = [MxAccessible new];
    node.owner = view;
    node.identifier = key;
    __weak MxView *weak = view;
    __weak MxAccessible *weakNode = node;
    node.action = ^int(int command, const char *text, long start, long end) {
      MxView *owner = weak;
      MxAccessible *live = weakNode;
      return owner && owner.access && live && owner.nodes[key] == live
        ? owner.access(owner.token, key.UTF8String, command, text, start, end) : 0;
    };
    view.nodes[key] = node;
  }
  node.parentNode = parent ? view.nodes[[NSString stringWithUTF8String:parent]] : nil;
  node.role = role;
  node.name = label ? [NSString stringWithUTF8String:label] : nil;
  node.bounds = CGRectMake(x, y, w, h);
  node.focused = focused;
  node.focusable = focusable;
  node.disabled = disabled;
  NSString *newValue = value ? [NSString stringWithUTF8String:value] : nil;
  BOOL changed = node.value != newValue && ![node.value isEqualToString:newValue];
  node.value = newValue;
  // AppKit input queries use the composition preview, while the AX node keeps the committed text.
  MxAxText *geometry = mx_editable_text(role) ? [[MxAxText alloc] initWithLines:lines value:imeText ?: newValue] : nil;
  node.textGeometry = imeMarked ? nil : geometry;
  if (focused && imeText) view.imeGeometry = geometry;
  BOOL selectionChanged = NO;
  if (mx_editable_text(role) && value && newValue) {
    NSUInteger first = mx_prefix_length(value, MIN(anchor, caret));
    NSUInteger last = mx_prefix_length(value, MAX(anchor, caret));
    NSRange selection = NSMakeRange(first, last >= first ? last - first : 0);
    selectionChanged = !NSEqualRanges(node.selection, selection);
    node.selection = selection;
    node.caret = caret < anchor ? first : last;
  }
  if (focused && changed) NSAccessibilityPostNotification(node, NSAccessibilityValueChangedNotification);
  if (focused && selectionChanged) NSAccessibilityPostNotification(node, NSAccessibilitySelectedTextChangedNotification);
  [view.nextNodes addObject:node];
}

void mxp_access_end(int token) {
  MxView *view = mx_view(token);
  if (!view) return;
  MxAccessible *focused = nil;
  NSMutableArray<MxAccessible *> *roots = [NSMutableArray arrayWithCapacity:view.nextNodes.count];
  NSMutableDictionary<NSString *, NSMutableArray<MxAccessible *> *> *children = nil;
  for (MxAccessible *node in view.nextNodes) {
    if (node.focused && !focused) focused = node;
    NSString *parent = node.parentNode.identifier;
    if (!parent) [roots addObject:node];
    else {
      if (!children) children = [NSMutableDictionary dictionary];
      if (!children[parent]) children[parent] = [NSMutableArray array];
      [children[parent] addObject:node];
    }
  }
  BOOL changed = ![(view.rootNodes ?: @[]) isEqualToArray:roots];
  for (MxAccessible *node in view.nextNodes) {
    NSArray *items = children[node.identifier];
    if ((!node.childNodes.count && !items.count) || [node.childNodes isEqualToArray:items]) continue;
    node.childNodes = items;
    changed = YES;
  }
  if (![(view.visibleNodes ?: @[]) isEqualToArray:view.nextNodes]) {
    NSSet *visible = [NSSet setWithArray:view.nextNodes];
    for (MxAccessible *node in view.visibleNodes) {
      if ([visible containsObject:node]) continue;
      node.childNodes = nil;
      node.parentNode = nil;
      node.focused = NO;
      [view.nodes removeObjectForKey:node.identifier];
    }
    view.visibleNodes = [view.nextNodes copy];
    changed = YES;
  }
  if (changed) {
    view.rootNodes = [roots copy];
    NSAccessibilityPostNotification(view, NSAccessibilityLayoutChangedNotification);
  }
  if (view.focusedNode != focused) {
    view.focusedNode = focused;
    if (focused) NSAccessibilityPostNotification(focused, NSAccessibilityFocusedUIElementChangedNotification);
  }
}
