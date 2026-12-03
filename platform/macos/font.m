#import "renderer.h"
#import "font.h"
#import <AppKit/NSFont.h>

#include <unistd.h>

static NSMutableDictionary<NSData *, NSString *> *memory_fonts;
static NSCache *faces;
static NSMutableArray *resolved_faces;

static NSString *string_of(const char *value) {
  return value && *value ? [NSString stringWithUTF8String:value] : nil;
}

static int register_path(NSString *path) {
  if (!path.length) return 0;
  NSURL *url = [NSURL fileURLWithPath:path];
  CFErrorRef error = NULL;
  bool registered = CTFontManagerRegisterFontsForURL((__bridge CFURLRef)url,
    kCTFontManagerScopeProcess, &error);
  bool already = error && CFErrorGetCode(error) == kCTFontManagerErrorAlreadyRegistered;
  if (error) CFRelease(error);
  if (registered) [faces removeAllObjects];
  return registered ? 2 : already ? 1 : 0;
}

int mxp_font_file(const char *path) {
  @autoreleasepool {
    NSString *name = string_of(path);
    return name ? register_path(mx_asset_path(name).stringByResolvingSymlinksInPath) : 0;
  }
}

static void remove_memory_fonts(void) {
  @autoreleasepool {
    for (NSString *path in memory_fonts.objectEnumerator) unlink(path.fileSystemRepresentation);
  }
}

int mxp_font_data(const void *bytes, long length) {
  if (!bytes || length <= 0) return 0;
  @autoreleasepool {
    NSData *data = [NSData dataWithBytesNoCopy:(void *)bytes length:length freeWhenDone:NO];
    if (memory_fonts[data]) return 1;
    NSString *pattern = [NSTemporaryDirectory() stringByAppendingPathComponent:@"moxyfontXXXXXX.ttf"];
    char *filename = strdup(pattern.fileSystemRepresentation);
    if (!filename) return 0;
    int file = mkstemps(filename, 4);
    NSString *path = file >= 0 ? [NSFileManager.defaultManager
      stringWithFileSystemRepresentation:filename length:strlen(filename)] : nil;
    free(filename);
    if (file < 0) return 0;
    close(file);
    int result = [data writeToFile:path atomically:NO] ? register_path(path) : 0;
    if (result != 2) {
      unlink(path.fileSystemRepresentation);
      return result;
    }
    if (!memory_fonts) {
      memory_fonts = [NSMutableDictionary new];
      atexit(remove_memory_fonts);
    }
    memory_fonts[[NSData dataWithBytes:bytes length:length]] = path;
    return result;
  }
}

void mxp_font_families(void (*emit)(void *, const char *), void *context) {
  @autoreleasepool {
    CFArrayRef available = CTFontManagerCopyAvailableFontFamilyNames();
    for (NSString *name in (__bridge NSArray *)available) emit(context, name.UTF8String);
    if (available) CFRelease(available);
  }
}

static CGFloat font_weight(int weight) {
  const CGFloat weights[] = {
    NSFontWeightUltraLight, NSFontWeightThin, NSFontWeightLight, NSFontWeightRegular,
    NSFontWeightMedium, NSFontWeightSemibold, NSFontWeightBold, NSFontWeightHeavy,
    NSFontWeightBlack,
  };
  if (weight <= 100) return weights[0];
  if (weight >= 900) return weights[8];
  int index = weight / 100 - 1;
  return weights[index] + (weights[index + 1] - weights[index]) * (weight % 100) / 100.0;
}

static CTFontRef preset_font(float size, int font, int weight) {
  CGFloat native_weight = font_weight(weight > 0 ? weight : font == 1 ? 600 : 400);
  NSFont *type = nil;
  if (font == 2) type = [NSFont monospacedSystemFontOfSize:size weight:native_weight];
  if (font == 3) type = [NSFont fontWithName:@"NewYorkMedium-Regular" size:size]
                      ?: [NSFont fontWithName:@"Georgia" size:size];
  if (!type) type = [NSFont systemFontOfSize:size weight:native_weight];
  return (CTFontRef)CFRetain((__bridge CFTypeRef)type);
}

CTFontRef mx_font(float size, int font) { return preset_font(size, font, 0); }

static CTFontDescriptorRef font_descriptor(NSString *family, int weight, int slant) {
  return CTFontDescriptorCreateWithAttributes((__bridge CFDictionaryRef)@{
    (__bridge NSString *)kCTFontFamilyNameAttribute: family,
    (__bridge NSString *)kCTFontTraitsAttribute: @{
      (__bridge NSString *)kCTFontWeightTrait: @(font_weight(weight)),
      (__bridge NSString *)kCTFontSymbolicTrait: @(slant ? kCTFontItalicTrait : 0),
    },
  });
}

static CTFontRef named_font(NSString *family, int weight, int slant, float size) {
  if (!family.length) return NULL;
  CTFontDescriptorRef search = font_descriptor(family, weight, slant);
  NSSet *required = [NSSet setWithObject:(__bridge NSString *)kCTFontFamilyNameAttribute];
  CTFontDescriptorRef match = CTFontDescriptorCreateMatchingFontDescriptor(search,
    (__bridge CFSetRef)required);
  CFRelease(search);
  CTFontRef font = match ? CTFontCreateWithFontDescriptor(match, size, NULL) : NULL;
  if (match) CFRelease(match);
  return font;
}

static NSMutableArray *features_of(NSString *settings) {
  NSMutableArray *features = [NSMutableArray new];
  NSCharacterSet *spaces = NSCharacterSet.whitespaceAndNewlineCharacterSet;
  for (NSString *piece in [settings componentsSeparatedByString:@","]) {
    NSArray<NSString *> *pair = [piece componentsSeparatedByString:@"="];
    if (pair.count != 2) continue;
    NSString *tag = [pair[0] stringByTrimmingCharactersInSet:spaces];
    NSScanner *scanner = [NSScanner scannerWithString:pair[1]];
    NSInteger value;
    if (tag.length != 4 || ![tag canBeConvertedToEncoding:NSASCIIStringEncoding] ||
        ![scanner scanInteger:&value] || !scanner.isAtEnd || value < 0) continue;
    [features addObject:@[tag, @(value)]];
  }
  return features;
}

static CTFontRef resolve_face(float size, int font, NSString *family, int weight, int slant,
  NSString *fallbacks, NSString *features, int effects) {
  int target_weight = weight > 0 ? weight : font == 1 ? 600 : 400;
  if (effects & MX_TEXT_BOLD) target_weight = MAX(700, target_weight);
  if (effects & MX_TEXT_ITALIC) slant = 1;
  int preset_weight = weight || (effects & MX_TEXT_BOLD) ? target_weight : 0;
  CTFontRef face = family ? named_font(family, target_weight, slant, size)
    : preset_font(size, font, preset_weight);
  NSArray<NSString *> *names = [fallbacks componentsSeparatedByString:@","];
  NSMutableArray *cascade = [NSMutableArray new];
  for (NSString *raw in names) {
    NSString *name = [raw stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
    if (!name.length) continue;
    if (!face) {
      face = named_font(name, target_weight, slant, size);
      if (face) continue;
    }
    CTFontDescriptorRef entry = font_descriptor(name, target_weight, slant);
    [cascade addObject:CFBridgingRelease(entry)];
  }
  if (!face) face = preset_font(size, font, preset_weight);
  if (target_weight >= 700 && !(CTFontGetSymbolicTraits(face) & kCTFontBoldTrait)) {
    CTFontRef styled = CTFontCreateCopyWithSymbolicTraits(face, 0, NULL, kCTFontBoldTrait,
      kCTFontBoldTrait);
    if (styled) { CFRelease(face); face = styled; }
  }
  if (slant && !(CTFontGetSymbolicTraits(face) & kCTFontItalicTrait)) {
    CTFontRef styled = CTFontCreateCopyWithSymbolicTraits(face, 0, NULL, kCTFontItalicTrait,
      kCTFontItalicTrait);
    if (styled) { CFRelease(face); face = styled; }
  }
  NSMutableArray *settings = features_of(features);
  if (!cascade.count && !settings.count) return face;
  NSMutableDictionary *attributes = [NSMutableDictionary new];
  if (cascade.count) {
    CFArrayRef defaults = CTFontCopyDefaultCascadeListForLanguages(face, NULL);
    if (defaults) [cascade addObjectsFromArray:CFBridgingRelease(defaults)];
    attributes[(__bridge NSString *)kCTFontCascadeListAttribute] = cascade;
  }
  if (settings.count) attributes[(__bridge NSString *)kCTFontFeatureSettingsAttribute] = settings;
  CTFontDescriptorRef options = CTFontDescriptorCreateWithAttributes((__bridge CFDictionaryRef)attributes);
  CTFontRef configured = CTFontCreateCopyWithAttributes(face, 0, NULL, options);
  CFRelease(options);
  if (!configured) return face;
  CFRelease(face);
  return configured;
}

CTFontRef mx_face(float size, int font, const char *family, int weight, int slant,
  const char *fallbacks, const char *features, int effects) {
  effects &= MX_TEXT_BOLD | MX_TEXT_ITALIC;
  NSString *name = string_of(family);
  NSString *cascade = string_of(fallbacks);
  NSString *settings = string_of(features);
  if (!name && !weight && !slant && !cascade && !settings && !effects) return mx_font(size, font);
  if (!faces) {
    faces = [NSCache new];
    faces.countLimit = 512;
  }
  NSArray *key = @[@(size), @(font), name ?: @"", @(weight), @(slant), cascade ?: @"",
    settings ?: @"", @(effects)];
  id cached = [faces objectForKey:key];
  if (cached) return (CTFontRef)CFRetain((__bridge CFTypeRef)cached);
  CTFontRef face = resolve_face(size, font, name, weight, slant, cascade, settings, effects);
  [faces setObject:(__bridge id)face forKey:key];
  return face;
}

static void face_metrics(CTFontRef face, void *metrics) {
  *(MxFontMetrics *)metrics = (MxFontMetrics){
    .ascent = CTFontGetAscent(face), .descent = CTFontGetDescent(face),
    .leading = MAX(0, CTFontGetLeading(face)), .cap_height = CTFontGetCapHeight(face),
    .x_height = CTFontGetXHeight(face), .units_per_em = (int)CTFontGetUnitsPerEm(face),
  };
}

void mxp_font_metrics(float size, int font, const char *family, int weight, int slant,
  const char *fallbacks, void *metrics) {
  CTFontRef face = mx_face(size, font, family, weight, slant, fallbacks, NULL, 0);
  face_metrics(face, metrics);
  CFRelease(face);
}

uint64_t mxp_font_resolve(int font, const char *family, int weight, int slant,
  const char *fallbacks, void (*emit)(void *, const char *), void *context) {
  @autoreleasepool {
    CTFontRef face = mx_face(16, font, family, weight, slant, fallbacks, NULL, 0);
    if (!face) return 0;
    if (!resolved_faces) resolved_faces = [NSMutableArray new];
    NSUInteger index = [resolved_faces indexOfObject:(__bridge id)face];
    if (index == NSNotFound) {
      index = resolved_faces.count;
      [resolved_faces addObject:(__bridge id)face];
    }
    NSString *name = CFBridgingRelease(CTFontCopyFamilyName(face));
    if (emit && name) emit(context, name.UTF8String);
    CFRelease(face);
    return index + 1;
  }
}

static CTFontRef sized_face(uint64_t id, float size) {
  if (!id || id > resolved_faces.count || !(size > 0 && size <= 8192)) return NULL;
  CTFontRef face = (__bridge CTFontRef)resolved_faces[id - 1];
  return CTFontCreateCopyWithAttributes(face, size, NULL, NULL);
}

void mxp_resolved_font_metrics(uint64_t id, float size, void *metrics) {
  if (!metrics) return;
  CTFontRef face = sized_face(id, size);
  if (!face) return;
  face_metrics(face, metrics);
  CFRelease(face);
}

void mxp_glyph_for_char(uint64_t id, uint32_t scalar, float size, void *metrics) {
  if (!metrics || scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff)) return;
  CTFontRef face = sized_face(id, size);
  if (!face) return;
  UniChar text[2] = {(UniChar)scalar, 0};
  CFIndex length = 1;
  if (scalar > 0xffff) {
    scalar -= 0x10000;
    text[0] = 0xd800 + (scalar >> 10);
    text[1] = 0xdc00 + (scalar & 0x3ff);
    length = 2;
  }
  CGGlyph glyphs[2] = {0};
  CTFontGetGlyphsForCharacters(face, text, glyphs, length);
  if (glyphs[0]) {
    CGGlyph glyph = glyphs[0];
    MxGlyphMetrics result = {.id = glyph};
    result.advance = CTFontGetAdvancesForGlyphs(face, kCTFontOrientationHorizontal,
      &glyph, NULL, 1);
    CGRect box = CTFontGetBoundingRectsForGlyphs(face, kCTFontOrientationHorizontal,
      &glyph, NULL, 1);
    if (!CGRectIsEmpty(box)) {
      result.left = CGRectGetMinX(box);
      result.top = -CGRectGetMaxY(box);
      result.width = CGRectGetWidth(box);
      result.height = CGRectGetHeight(box);
    }
    *(MxGlyphMetrics *)metrics = result;
  }
  CFRelease(face);
}
