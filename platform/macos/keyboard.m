#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import "../platform.h"
#import "keyequivalents.h"

static MxKeyboardLayout keyboard_layout;
static id observer;
static unsigned generation;
static NSString *translated_layout;
static NSDictionary<NSString *, NSString *> *shifted_keys;
static NSSet<NSString *> *shifted_symbols;

static TISInputSourceRef keyboard_source(NSString *identifier) {
  TISInputSourceRef source = TISCopyCurrentKeyboardLayoutInputSource();
  if (!identifier.length) return source;
  NSString *key = (__bridge NSString *)kTISPropertyInputSourceID;
  if (source) {
    NSString *current = (__bridge NSString *)TISGetInputSourceProperty(source, kTISPropertyInputSourceID);
    if ([current isEqualToString:identifier]) return source;
    CFRelease(source);
  }
  NSArray *installed = CFBridgingRelease(TISCreateInputSourceList(
    (__bridge CFDictionaryRef)@{key: identifier}, true));
  return installed.firstObject ? (TISInputSourceRef)CFBridgingRetain(installed.firstObject) : NULL;
}

static NSString *translate_key(const UCKeyboardLayout *layout, UInt16 code, UInt32 modifiers) {
  UInt32 dead = 0;
  UniChar characters[8];
  UniCharCount length = 0;
  OSStatus status = UCKeyTranslate(layout, code, kUCKeyActionDown, modifiers, LMGetKbdType(),
    kUCKeyTranslateNoDeadKeysMask, &dead, 8, &length, characters);
  if (status != noErr || !length || [NSCharacterSet.controlCharacterSet characterIsMember:characters[0]])
    return nil;
  return [NSString stringWithCharacters:characters length:length];
}

static void load_layout(NSString *identifier) {
  if (translated_layout && [translated_layout isEqualToString:identifier]) return;
  translated_layout = identifier;
  NSMutableDictionary *by_key = [NSMutableDictionary dictionary];
  NSMutableSet *symbols = [NSMutableSet set];
  TISInputSourceRef source = keyboard_source(identifier);
  if (source) {
    CFDataRef data = TISGetInputSourceProperty(source, kTISPropertyUnicodeKeyLayoutData);
    const UCKeyboardLayout *layout = data ? (const UCKeyboardLayout *)CFDataGetBytePtr(data) : NULL;
    if (layout) {
      for (UInt16 code = 0; code < 128; code++) {
        NSString *base = translate_key(layout, code, 0);
        NSString *shifted = translate_key(layout, code, shiftKey >> 8);
        if (base && !by_key[base]) by_key[base] = shifted ?: base;
        if (shifted) [symbols addObject:shifted];
      }
    }
    CFRelease(source);
  }
  shifted_keys = by_key;
  shifted_symbols = symbols;
}

static NSString *localized_key(NSString *layout, NSString *authored) {
  NSString *prefix = @"com.apple.keylayout.";
  if (![layout hasPrefix:prefix] || authored.length != 1) return authored;
  NSString *identifier = [layout substringFromIndex:prefix.length];
  size_t rows = sizeof(equivalent_rows) / sizeof(*equivalent_rows);
  for (size_t i = 0; i < rows; i++) {
    const MxKeyEquivalentRow *row = &equivalent_rows[i];
    if (![row->identifier isEqualToString:identifier]) continue;
    NSRange index = [row->authored rangeOfString:authored options:NSLiteralSearch];
    return index.location != NSNotFound ? [row->localized substringWithRange:index] : authored;
  }
  return authored;
}

int mxp_key_equivalent(const char *id, const char *key, int modifiers,
    char *matched, char *label, int capacity, int *match_modifiers) {
  if (!key || capacity <= 0 || !matched || !label || !match_modifiers) return 0;
  @autoreleasepool {
    NSString *authored = [NSString stringWithUTF8String:key];
    if (!authored.length) return 0;
    NSString *layout = id ? [NSString stringWithUTF8String:id] : @"";
    load_layout(layout);
    NSString *display = localized_key(layout, authored);
    NSString *stroke = display;
    *match_modifiers = modifiers;
    if (modifiers & MX_SHIFT) stroke = shifted_keys[display] ?: display;
    else if (!shifted_keys[display] && [shifted_symbols containsObject:display])
      *match_modifiers |= MX_SHIFT;
    return [stroke getCString:matched maxLength:(NSUInteger)capacity encoding:NSUTF8StringEncoding] &&
      [display getCString:label maxLength:(NSUInteger)capacity encoding:NSUTF8StringEncoding];
  }
}

static void report_layout(void) {
  if (!keyboard_layout) return;
  TISInputSourceRef source = TISCopyCurrentKeyboardLayoutInputSource();
  if (!source) {
    keyboard_layout(NULL, NULL);
    return;
  }
  NSString *identifier = (__bridge NSString *)TISGetInputSourceProperty(source, kTISPropertyInputSourceID);
  NSString *name = (__bridge NSString *)TISGetInputSourceProperty(source, kTISPropertyLocalizedName);
  keyboard_layout(identifier.UTF8String, name.UTF8String);
  CFRelease(source);
}

void mxp_watch_keyboard_layout(MxKeyboardLayout receive) {
  NSDistributedNotificationCenter *center = NSDistributedNotificationCenter.defaultCenter;
  keyboard_layout = receive;
  if (!receive) {
    generation++;
    if (observer) [center removeObserver:observer];
    observer = nil;
    translated_layout = nil;
    shifted_keys = nil;
    shifted_symbols = nil;
    return;
  }
  if (!observer) {
    unsigned stamp = ++generation;
    observer = [center addObserverForName:(__bridge NSString *)kTISNotifySelectedKeyboardInputSourceChanged
      object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *notification) {
        (void)notification;
        if (stamp == generation) report_layout();
      }];
  }
  report_layout();
}
