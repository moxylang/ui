#import <AppKit/AppKit.h>
#import "../platform.h"

static void (*appearance_changed)(void);
static char appearance_context;
static BOOL appearance_override;

@interface MxAppearanceObserver : NSObject
@end

@implementation MxAppearanceObserver
- (void)observeValueForKeyPath:(NSString *)keyPath ofObject:(id)object
                       change:(NSDictionary<NSKeyValueChangeKey, id> *)change context:(void *)context {
  if (context == &appearance_context) {
    if (appearance_changed) appearance_changed();
  } else {
    [super observeValueForKeyPath:keyPath ofObject:object change:change context:context];
  }
}
@end

static MxAppearanceObserver *observer;

int mxp_appearance(void) {
  NSAppearance *appearance = NSApp.effectiveAppearance;
  NSString *name = appearance.name;
  if ([name isEqualToString:NSAppearanceNameVibrantDark] ||
      [name isEqualToString:NSAppearanceNameAccessibilityHighContrastVibrantDark])
    return MX_APPEARANCE_VIBRANT_DARK;
  if ([name isEqualToString:NSAppearanceNameVibrantLight] ||
      [name isEqualToString:NSAppearanceNameAccessibilityHighContrastVibrantLight])
    return MX_APPEARANCE_VIBRANT_LIGHT;
  NSString *base = [appearance bestMatchFromAppearancesWithNames:@[NSAppearanceNameAqua,
                                                                  NSAppearanceNameDarkAqua]];
  return [base isEqualToString:NSAppearanceNameDarkAqua] ? MX_APPEARANCE_DARK : MX_APPEARANCE_LIGHT;
}

void mxp_set_appearance(int appearance) {
  NSString *name = nil;
  switch (appearance) {
    case MX_APPEARANCE_SYSTEM: break;
    case MX_APPEARANCE_LIGHT: name = NSAppearanceNameAqua; break;
    case MX_APPEARANCE_VIBRANT_LIGHT: name = NSAppearanceNameVibrantLight; break;
    case MX_APPEARANCE_DARK: name = NSAppearanceNameDarkAqua; break;
    case MX_APPEARANCE_VIBRANT_DARK: name = NSAppearanceNameVibrantDark; break;
    default: return;
  }
  appearance_override = name != nil;
  NSApp.appearance = name ? [NSAppearance appearanceNamed:name] : nil;
}

void mxp_watch_appearance(void (*changed)(void)) {
  appearance_changed = changed;
  if (changed && !observer) {
    observer = [MxAppearanceObserver new];
    [NSApp addObserver:observer forKeyPath:@"effectiveAppearance" options:0 context:&appearance_context];
  } else if (!changed && observer) {
    [NSApp removeObserver:observer forKeyPath:@"effectiveAppearance" context:&appearance_context];
    observer = nil;
    if (appearance_override) mxp_set_appearance(MX_APPEARANCE_SYSTEM);
  }
}
