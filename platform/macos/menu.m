#import "menu.h"

#import <AppKit/AppKit.h>

@interface MxMenuItem : NSMenuItem
@property uint64_t revision;
@end
@implementation MxMenuItem
@end

@interface MxMenuTarget : NSObject <NSMenuItemValidation>
@property MxMenuAction callback;
- (void)activate:(MxMenuItem *)item;
- (void)quit:(id)sender;
@end

@implementation MxMenuTarget
- (void)activate:(MxMenuItem *)item {
  if (self.callback) self.callback(mx_mac_menu_window(), (int)item.tag, item.revision, 1);
}
- (BOOL)validateMenuItem:(NSMenuItem *)item {
  if (item.action == @selector(quit:)) return YES;
  MxMenuItem *entry = (MxMenuItem *)item;
  return [entry isKindOfClass:MxMenuItem.class] && self.callback &&
    self.callback(mx_mac_menu_window(), (int)entry.tag, entry.revision, 0) != 0;
}
- (void)quit:(id)sender { (void)sender; mxp_quit(); }
@end

static MxMenuTarget *target;
static MxMenuTarget *dock_target;

@interface MxDockDelegate : NSObject <NSApplicationDelegate>
@property (weak) id<NSApplicationDelegate> previous;
@property NSMenu *menu;
@end

@implementation MxDockDelegate
- (BOOL)respondsToSelector:(SEL)selector {
  return [super respondsToSelector:selector] || [self.previous respondsToSelector:selector];
}
- (id)forwardingTargetForSelector:(SEL)selector {
  id previous = self.previous;
  if ([previous respondsToSelector:selector]) return previous;
  return [super forwardingTargetForSelector:selector];
}
- (NSMenu *)applicationDockMenu:(NSApplication *)application {
  if (self.menu) return self.menu;
  id<NSApplicationDelegate> previous = self.previous;
  if ([previous respondsToSelector:_cmd]) return [previous applicationDockMenu:application];
  return nil;
}
@end

static MxDockDelegate *dock_delegate;

int mxp_menu_supported(void) { return NSThread.isMainThread && NSApp != nil; }

void *mxp_menu_begin(void) {
  if (!mxp_menu_supported()) return NULL;
  NSMenu *bar = [NSMenu new];
  if (!target) target = [MxMenuTarget new];
  NSString *name = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleName"];
  if (!name.length) name = NSProcessInfo.processInfo.processName;
  NSMenuItem *app = [bar addItemWithTitle:name action:nil keyEquivalent:@""];
  app.submenu = [[NSMenu alloc] initWithTitle:name];
  NSMenuItem *quit = [app.submenu addItemWithTitle:[@"Quit " stringByAppendingString:name]
    action:@selector(quit:) keyEquivalent:@"q"];
  quit.target = target;
  return (__bridge_retained void *)[NSMutableArray arrayWithObject:bar];
}

void *mxp_dock_menu_begin(void) {
  if (!mxp_menu_supported()) return NULL;
  return (__bridge_retained void *)[NSMutableArray arrayWithObject:[NSMenu new]];
}

int mxp_menu_add(void *raw, int parent, const char *title, int kind, int command) {
  NSMutableArray<NSMenu *> *build = (__bridge NSMutableArray *)raw;
  if (!build || parent < 0 || (NSUInteger)parent >= build.count) return -1;
  NSMenu *menu = build[(NSUInteger)parent];
  if (kind == MX_MENU_SEPARATOR) {
    [menu addItem:NSMenuItem.separatorItem];
    return 0;
  }
  NSString *name = title ? [NSString stringWithUTF8String:title] : nil;
  if (!name.length) return -1;
  if (kind == MX_MENU_SUBMENU) {
    NSMenuItem *entry = [menu addItemWithTitle:name action:nil keyEquivalent:@""];
    entry.submenu = [[NSMenu alloc] initWithTitle:name];
    [build addObject:entry.submenu];
    return (int)build.count - 1;
  }
  if (kind != MX_MENU_ACTION || command <= 0) return -1;
  MxMenuItem *entry = [[MxMenuItem alloc] initWithTitle:name action:@selector(activate:)
    keyEquivalent:@""];
  entry.tag = command;
  [menu addItem:entry];
  return 0;
}

static NSMenu *finish_menu(void *raw, uint64_t revision, MxMenuTarget *actions, int publish) {
  NSArray<NSMenu *> *build = (__bridge_transfer NSArray *)raw;
  if (!build.count || !publish) return nil;
  for (NSMenu *menu in build) {
    for (NSMenuItem *item in menu.itemArray) {
      if (![item isKindOfClass:MxMenuItem.class]) continue;
      ((MxMenuItem *)item).revision = revision;
      item.target = actions;
    }
  }
  return build[0];
}

void mxp_menu_end(void *raw, uint64_t revision, MxMenuAction callback, int publish) {
  NSMenu *bar = finish_menu(raw, revision, target, publish);
  if (!bar) return;
  target.callback = callback;
  NSApp.mainMenu = bar;
}

void mxp_dock_menu_end(void *raw, uint64_t revision, MxMenuAction callback, int publish) {
  if (!dock_target) dock_target = [MxMenuTarget new];
  NSMenu *menu = finish_menu(raw, revision, dock_target, publish);
  if (!menu) return;
  dock_target.callback = callback;
  if (!dock_delegate && !menu.numberOfItems) return;
  if (!dock_delegate) dock_delegate = [MxDockDelegate new];
  dock_delegate.menu = menu.numberOfItems ? menu : nil;
  if (NSApp.delegate != dock_delegate) {
    dock_delegate.previous = NSApp.delegate;
    NSApp.delegate = dock_delegate;
  }
}

void mx_mac_menu_reset(void) {
  target.callback = NULL;
  dock_target.callback = NULL;
  if (dock_delegate && NSApp.delegate == dock_delegate) NSApp.delegate = dock_delegate.previous;
  NSApp.mainMenu = [NSMenu new];
  target = nil;
  dock_target = nil;
  dock_delegate = nil;
}
