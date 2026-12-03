#import "renderer.h"
#import "font.h"

enum { horizontal_phases = 4 };

int mxp_subpixel_text_supported(int token) { (void)token; return 0; }
int mxp_default_text_rendering(void) { return MX_TEXT_GRAYSCALE; }
void mxp_text_rendering(void *frame, int mode) { (void)frame; (void)mode; }

static CTLineRef mx_line(const char *text, float size, int font) {
  NSString *string = text ? [NSString stringWithUTF8String:text] : nil;
  if (!string.length || size <= 0 || !isfinite(size)) return NULL;
  static NSCache *lines;
  static dispatch_once_t once;
  dispatch_once(&once, ^{
    lines = [NSCache new];
    lines.countLimit = 2048;
    lines.totalCostLimit = 4 * 1024 * 1024;
  });
  NSString *key = [NSString stringWithFormat:@"%a/%d/%@", size, font, string];
  id cached = [lines objectForKey:key];
  if (cached) return (CTLineRef)CFRetain((__bridge CFTypeRef)cached);
  CTFontRef type = mx_font(size, font);
  NSDictionary *attrs = @{(__bridge NSString *)kCTFontAttributeName: (__bridge id)type};
  NSAttributedString *attr = [[NSAttributedString alloc] initWithString:string attributes:attrs];
  CFRelease(type);
  CTLineRef line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)attr);
  if (line) [lines setObject:(__bridge id)line forKey:key cost:64 + string.length * 24];
  return line;
}

float mxp_text_width(const char *text, float size, int font) {
  @autoreleasepool {
    CTLineRef line = mx_line(text, size, font);
    if (!line) return 0;
    float width = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    CFRelease(line);
    return width;
  }
}

float mxp_text_height(const char *text, float size, int font) {
  @autoreleasepool {
    CTLineRef line = mx_line(text, size, font);
    if (!line) return 0;
    CGFloat ascent, descent;
    CTLineGetTypographicBounds(line, &ascent, &descent, NULL);
    CFRelease(line);
    return ascent + descent;
  }
}

float mxp_text_baseline(const char *text, float size, int font) {
  @autoreleasepool {
    CTLineRef line = mx_line(text, size, font);
    if (!line) return -1;
    CGFloat ascent;
    CTLineGetTypographicBounds(line, &ascent, NULL, NULL);
    CFRelease(line);
    return ascent;
  }
}

static MxGlyphPlacement mx_atlas_glyph(MxRenderer *renderer, CTFontRef font, CGGlyph glyph,
  NSString *name, float scale, unsigned phase, BOOL color) {
  CGFloat size = CTFontGetSize(font) * scale;
  NSString *key = [NSString stringWithFormat:@"%@/%a/%u/%u", name, size, glyph, phase];
  MxGlyphPlacement result = {0};
  NSValue *cached = renderer.glyphs[key];
  if (cached) {
    [cached getValue:&result size:sizeof(result)];
    return result;
  }

  CTFontRef scaled = CTFontCreateCopyWithAttributes(font, size, NULL, NULL);
  if (!scaled) return result;
  CGRect bounds = CTFontGetBoundingRectsForGlyphs(scaled, kCTFontOrientationHorizontal, &glyph, NULL, 1);
  if (CGRectIsEmpty(bounds)) goto done;
  CGFloat offset = (CGFloat)phase / horizontal_phases;
  double left = floor(CGRectGetMinX(bounds) + offset) - 1;
  double bottom = floor(CGRectGetMinY(bounds)) - 1;
  double right = ceil(CGRectGetMaxX(bounds) + offset) + 1;
  double top = ceil(CGRectGetMaxY(bounds)) + 1;
  double w = right - left, h = top - bottom;
  if (!(w > 0 && w < MX_GLYPH_ATLAS_SIDE && h > 0 && h < MX_GLYPH_ATLAS_SIDE) ||
      left < INT32_MIN || right > INT32_MAX || bottom < INT32_MIN || top > INT32_MAX) goto done;
  uint32_t width = (uint32_t)w, height = (uint32_t)h;

  CGColorSpaceRef space = color ? CGColorSpaceCreateWithName(kCGColorSpaceSRGB) : NULL;
  CGBitmapInfo mode = color ? kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big
                            : (CGBitmapInfo)kCGImageAlphaOnly;
  CGContextRef mask = CGBitmapContextCreate(NULL, width, height, 8, 0, space, mode);
  if (space) CGColorSpaceRelease(space);
  if (!mask) goto done;
  CGContextSetRGBFillColor(mask, 1, 1, 1, 1);
  CGContextSetShouldSmoothFonts(mask, false);
  if (!color) {
    CGContextSetAllowsFontSubpixelPositioning(mask, true);
    CGContextSetShouldSubpixelPositionFonts(mask, true);
    CGContextSetAllowsFontSubpixelQuantization(mask, false);
    CGContextSetShouldSubpixelQuantizeFonts(mask, false);
  }
  CGPoint origin = {offset - left, -bottom};
  CTFontDrawGlyphs(scaled, &glyph, &origin, 1, mask);
  size_t stride = CGBitmapContextGetBytesPerRow(mask);
  MxGlyphRaster raster = {
    .pixels = CGBitmapContextGetData(mask), .length = (size_t)height * stride, .stride = stride,
    .left = (int32_t)left, .top = (int32_t)top, .width = width, .height = height,
    .kind = color ? MX_GLYPH_COLOR : MX_GLYPH_MASK, .padded = true,
  };
  if (mx_glyph_atlas_insert(renderer.glyphAtlas, &raster, &result)) {
    id<MTLTexture> page = [renderer glyphPage:result.page];
    if (page)
      [page replaceRegion:MTLRegionMake2D(result.x, result.y, width, height) mipmapLevel:0
                withBytes:raster.pixels bytesPerRow:stride];
    else result.width = 0;
  }
  CGContextRelease(mask);

done:
  CFRelease(scaled);
  renderer.glyphs[key] = [NSValue value:&result withObjCType:@encode(MxGlyphPlacement)];
  return result;
}

static NSString *atlas_face_name(CTFontRef font) {
  NSString *name = CFBridgingRelease(CTFontCopyPostScriptName(font));
  NSDictionary *axes = CFBridgingRelease(CTFontCopyVariation(font));
  if (!axes.count) return name;
  NSMutableString *instance = [name mutableCopy];
  for (NSNumber *axis in [axes.allKeys sortedArrayUsingSelector:@selector(compare:)]) {
    [instance appendFormat:@"/%@=%@", axis, axes[axis]];
  }
  return instance;
}

static void draw_line(CTLineRef line, void *raw, float x, float y, uint32_t color,
                      float cx, float cy, float cw, float ch, float opacity) {
  if (!isfinite(x) || !isfinite(y)) return;
  MxRenderFrame *frame = raw;
  const float scale = MAX(1, frame->scale);
  CGFloat ascent;
  CTLineGetTypographicBounds(line, &ascent, NULL, NULL);
  float baseline = roundf((y + ascent) * scale) / scale;
  const float clip[4] = {cx, cy, cw, ch};
  CFArrayRef runs = CTLineGetGlyphRuns(line);
  for (CFIndex r = 0; r < CFArrayGetCount(runs); r++) {
    CTRunRef run = (CTRunRef)CFArrayGetValueAtIndex(runs, r);
    CFDictionaryRef attributes = CTRunGetAttributes(run);
    CTFontRef type = CFDictionaryGetValue(attributes, kCTFontAttributeName);
    if (!type) continue;
    CFNumberRef rgba = CFDictionaryGetValue(attributes, CFSTR("org.moxyui.rgba"));
    SInt64 encoded = color;
    if (rgba) CFNumberGetValue(rgba, kCFNumberSInt64Type, &encoded);
    if ((encoded & 255) == 0) continue;
    NSString *name = atlas_face_name(type);
    BOOL is_color = (CTFontGetSymbolicTraits(type) & kCTFontTraitColorGlyphs) != 0;
    CFIndex count = CTRunGetGlyphCount(run);
    const CGGlyph *glyphs = CTRunGetGlyphsPtr(run);
    const CGPoint *positions = CTRunGetPositionsPtr(run);
    for (CFIndex i = 0; i < count; i++) {
      CGGlyph glyph;
      CGPoint position;
      if (glyphs) glyph = glyphs[i];
      else CTRunGetGlyphs(run, CFRangeMake(i, 1), &glyph);
      if (positions) position = positions[i];
      else CTRunGetPositions(run, CFRangeMake(i, 1), &position);
      double pixels = (x + position.x) * scale;
      if (!isfinite(pixels) || !isfinite(position.y)) continue;
      unsigned phase = is_color ? 0 : mx_glyph_subpixel_x(&pixels);
      MxGlyphPlacement item = mx_atlas_glyph(frame->renderer, type, glyph, name, scale, phase, is_color);
      MxInstance draw;
      if (mx_scene_glyph(&draw, &item, pixels, (baseline - position.y) * scale, scale,
          is_color, true, clip, (uint32_t)encoded, opacity))
        [frame->renderer append:draw page:item.page];
    }
  }
}

void mxp_text(void *raw, const char *text, float x, float y, float size, int font,
              uint32_t color, float cx, float cy, float cw, float ch, float opacity) {
  if (!raw || cw <= 0 || ch <= 0 || (color & 255) == 0 || opacity <= 0) return;
  CTLineRef line = mx_line(text, size, font);
  if (!line) return;
  draw_line(line, raw, x, y, color, cx, cy, cw, ch, opacity);
  CFRelease(line);
}

typedef struct {
  CFMutableAttributedStringRef text;
  CTLineRef shaped;
  int direction;
} MxRich;

static NSUInteger mx_utf16_offset(const char *text, long byte);
static long mx_utf8_offset(NSString *text, NSUInteger char_index);

void *mxp_rich_new(void) {
  MxRich *line = calloc(1, sizeof(*line));
  if (line) line->text = CFAttributedStringCreateMutable(NULL, 0);
  if (line && !line->text) { free(line); return NULL; }
  return line;
}

void mxp_rich_direction(void *raw, int direction) {
  MxRich *line = raw;
  if (!line || line->direction == direction) return;
  line->direction = direction;
  if (line->shaped) {
    CFRelease(line->shaped);
    line->shaped = NULL;
  }
}

static void rich_paragraph_style(MxRich *line) {
  CFRange range = CFRangeMake(0, CFAttributedStringGetLength(line->text));
  if (!range.length) return;
  if (line->direction != 1 && line->direction != 2) {
    CFAttributedStringRemoveAttribute(line->text, range, kCTParagraphStyleAttributeName);
    return;
  }
  CTWritingDirection direction = line->direction == 2 ? kCTWritingDirectionRightToLeft
    : kCTWritingDirectionLeftToRight;
  CTParagraphStyleSetting setting = {
    kCTParagraphStyleSpecifierBaseWritingDirection, sizeof(direction), &direction,
  };
  CTParagraphStyleRef style = CTParagraphStyleCreate(&setting, 1);
  if (style) {
    CFAttributedStringSetAttribute(line->text, range, kCTParagraphStyleAttributeName, style);
    CFRelease(style);
  }
}

void mxp_rich_add(void *raw, const char *text, float size, int font, uint32_t color, int effects,
  const char *family, int weight, int slant, const char *fallbacks, const char *features) {
  if (!raw || !text || size <= 0 || size > 8192 || !isfinite(size)) return;
  NSString *value = [NSString stringWithUTF8String:text];
  if (!value.length) return;
  MxRich *line = raw;
  CTFontRef typeface = mx_face(size, font, family, weight, slant, fallbacks, features, effects);
  NSDictionary *attributes = @{
    (__bridge NSString *)kCTFontAttributeName: (__bridge id)typeface,
    @"org.moxyui.rgba": @((SInt64)color),
  };
  NSAttributedString *run = [[NSAttributedString alloc] initWithString:value attributes:attributes];
  [(__bridge NSMutableAttributedString *)line->text appendAttributedString:run];
  CFRelease(typeface);
  if (line->shaped) {
    CFRelease(line->shaped);
    line->shaped = NULL;
  }
}

static CTLineRef rich_line(MxRich *line) {
  if (!line->shaped && CFAttributedStringGetLength(line->text)) {
    rich_paragraph_style(line);
    line->shaped = CTLineCreateWithAttributedString(line->text);
  }
  return line->shaped;
}

void mxp_rich_size(void *raw, float *width, float *height, float *baseline) {
  CTLineRef line = rich_line(raw);
  if (!line) return;
  CGFloat ascent = 0, descent = 0, leading = 0;
  *width = CTLineGetTypographicBounds(line, &ascent, &descent, &leading);
  *height = ceil(ascent + descent + MAX(leading, 0));
  if (baseline) *baseline = ascent;
}

void mxp_rich_glyphs(void *raw, MxGlyphEmit emit, void *context) {
  if (!raw || !emit) return;
  MxRich *rich = raw;
  CTLineRef line = rich_line(rich);
  if (line) mx_line_glyphs(line, CFAttributedStringGetString(rich->text), emit, context);
}

void mxp_rich_wrap(void *raw, float width, void (*emit)(void *, long), void *context) {
  MxRich *line = raw;
  rich_paragraph_style(line);
  NSString *value = (__bridge NSString *)CFAttributedStringGetString(line->text);
  CTTypesetterRef setter = CTTypesetterCreateWithAttributedString(line->text);
  CFIndex offset = 0, length = value.length;
  long bytes = 0;
  while (offset < length) {
    CFIndex count = setter ? CTTypesetterSuggestLineBreak(setter, offset, width) : 0;
    if (!count && setter) count = CTTypesetterSuggestClusterBreak(setter, offset, width);
    if (!count) count = NSMaxRange([value rangeOfComposedCharacterSequenceAtIndex:offset]) - offset;
    NSString *part = [value substringWithRange:NSMakeRange(offset, count)];
    bytes += [part lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
    emit(context, bytes);
    offset += count;
  }
  if (setter) CFRelease(setter);
}

long mxp_rich_hit(void *raw, float x) {
  MxRich *rich = raw;
  CTLineRef line = rich_line(rich);
  if (!line) return 0;
  NSString *value = (__bridge NSString *)CFAttributedStringGetString(rich->text);
  CFIndex index = CTLineGetStringIndexForPosition(line, CGPointMake(x, 0));
  if (index == kCFNotFound) return 0;
  if (index > 0 && (NSUInteger)index < value.length) {
    index = [value rangeOfComposedCharacterSequenceAtIndex:index].location;
  }
  return mx_utf8_offset(value, index);
}

CTLineRef mx_mac_copy_editor_line(const char *text, void *shape) {
  if (!shape) return mx_line(text, 14, 0);
  CTLineRef line = rich_line(shape);
  return line ? CFRetain(line) : NULL;
}

float mxp_rich_offset(void *raw, long byte) {
  MxRich *rich = raw;
  CTLineRef line = rich_line(rich);
  if (!line) return 0;
  NSString *value = (__bridge NSString *)CFAttributedStringGetString(rich->text);
  return CTLineGetOffsetForStringIndex(line, mx_utf16_offset(value.UTF8String, byte), NULL);
}

void mxp_rich_ranges(void *raw, long start, long end, void (*emit)(void *, float, float),
                     void *context) {
  MxRich *rich = raw;
  CTLineRef line = rich_line(rich);
  if (!line || end <= start) return;
  NSString *value = (__bridge NSString *)CFAttributedStringGetString(rich->text);
  const char *text = value.UTF8String;
  CFIndex from = mx_utf16_offset(text, start), to = mx_utf16_offset(text, end);
  __block double left = 0, right = 0, pair_start = 0;
  __block bool paired = false, selected = false, open = false;
  // core text visits the two edges of each visual cluster, including right-to-left clusters.
  CTLineEnumerateCaretOffsets(line, ^(double x, CFIndex index, bool leading, bool *stop) {
    (void)leading;
    (void)stop;
    bool inside = index >= from && index < to;
    if (!paired) {
      pair_start = x;
      selected = inside;
    } else if (selected || inside) {
      if (!open) left = pair_start;
      right = x;
      open = true;
    } else if (open) {
      if (right > left) emit(context, left, right);
      open = false;
    }
    paired = !paired;
  });
  if (open && right > left) emit(context, left, right);
}

void mxp_rich_paint(void *raw, void *frame, float x, float y, float cx, float cy, float cw,
                    float ch, float opacity) {
  if (!frame || cw <= 0 || ch <= 0 || opacity <= 0) return;
  CTLineRef line = rich_line(raw);
  if (!line) return;
  draw_line(line, frame, x, y, 0xffffffff, cx, cy, cw, ch, opacity);
}

void mxp_rich_free(void *raw) {
  MxRich *line = raw;
  if (!line) return;
  if (line->shaped) CFRelease(line->shaped);
  CFRelease(line->text);
  free(line);
}

static NSUInteger mx_utf16_offset(const char *text, long byte) {
  NSUInteger length = strlen(text);
  NSUInteger prefix = byte > 0 ? MIN((NSUInteger)byte, length) : 0;
  NSString *part = [[NSString alloc] initWithBytes:text length:prefix encoding:NSUTF8StringEncoding];
  return part.length;
}

static long mx_utf8_offset(NSString *text, NSUInteger char_index) {
  if (char_index > text.length) char_index = text.length;
  return [[text substringToIndex:char_index] lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
}

long mxp_text_step(const char *text, long byte, int direction) {
  @autoreleasepool {
    if (!text) return 0;
    NSString *string = [NSString stringWithUTF8String:text];
    NSUInteger current = mx_utf16_offset(text, byte);
    if (direction < 0) {
      if (!current) return 0;
      return mx_utf8_offset(string, [string rangeOfComposedCharacterSequenceAtIndex:current - 1].location);
    }
    if (current >= string.length) return strlen(text);
    return mx_utf8_offset(string, NSMaxRange([string rangeOfComposedCharacterSequenceAtIndex:current]));
  }
}

long mxp_text_word(const char *text, long byte, int direction) {
  @autoreleasepool {
    if (!text) return 0;
    NSString *string = [NSString stringWithUTF8String:text];
    if (!string.length) return 0;
    NSUInteger current = mx_utf16_offset(text, byte);
    __block NSUInteger target = direction < 0 ? 0 : string.length;
    NSStringEnumerationOptions options = NSStringEnumerationByWords | NSStringEnumerationSubstringNotRequired;
    if (direction < 0) options |= NSStringEnumerationReverse;
    [string enumerateSubstringsInRange:NSMakeRange(0, string.length) options:options
        usingBlock:^(NSString *part, NSRange range, NSRange context, BOOL *stop) {
      (void)part;
      (void)context;
      NSUInteger edge = direction < 0 ? range.location : NSMaxRange(range);
      if (direction < 0 ? edge < current : edge > current) {
        target = edge;
        *stop = YES;
      }
    }];
    return mx_utf8_offset(string, target);
  }
}

long mxp_text_hit(const char *text, float size, int font, float x) {
  @autoreleasepool {
    CTLineRef line = mx_line(text, size, font);
    if (!line) return 0;
    NSString *string = [NSString stringWithUTF8String:text];
    CFIndex index = CTLineGetStringIndexForPosition(line, CGPointMake(x, 0));
    if (index != kCFNotFound && index > 0 && (NSUInteger)index < string.length) {
      index = [string rangeOfComposedCharacterSequenceAtIndex:index].location;
    }
    CFRelease(line);
    return index == kCFNotFound ? 0 : mx_utf8_offset(string, index);
  }
}

float mxp_text_offset(const char *text, float size, int font, long byte) {
  @autoreleasepool {
    CTLineRef line = mx_line(text, size, font);
    if (!line) return 0;
    float offset = CTLineGetOffsetForStringIndex(line, mx_utf16_offset(text, byte), NULL);
    CFRelease(line);
    return offset;
  }
}

long mxp_text_break(const char *text, float size, int font, float width) {
  @autoreleasepool {
    if (!text || size <= 0 || width <= 0) return 0;
    NSString *string = [NSString stringWithUTF8String:text];
    if (!string.length) return 0;
    CTFontRef type = mx_font(size, font);
    NSDictionary *attrs = @{(__bridge NSString *)kCTFontAttributeName: (__bridge id)type};
    NSAttributedString *attr = [[NSAttributedString alloc] initWithString:string attributes:attrs];
    CFRelease(type);
    CTTypesetterRef setter = CTTypesetterCreateWithAttributedString((__bridge CFAttributedStringRef)attr);
    CFIndex count = CTTypesetterSuggestLineBreak(setter, 0, width);
    if (!count) count = CTTypesetterSuggestClusterBreak(setter, 0, width);
    CFRelease(setter);
    if (!count) count = NSMaxRange([string rangeOfComposedCharacterSequenceAtIndex:0]);
    return mx_utf8_offset(string, count);
  }
}

float mxp_text_min_width(const char *text, float size, int font) {
  @autoreleasepool {
    if (!text || size <= 0) return 0;
    NSString *value = [NSString stringWithUTF8String:text];
    if (!value.length) return 0;
    CFStringTokenizerRef tokens = CFStringTokenizerCreate(NULL, (__bridge CFStringRef)value,
      CFRangeMake(0, value.length), kCFStringTokenizerUnitLineBreak, NULL);
    if (!tokens) return mxp_text_width(text, size, font);
    float width = 0;
    while (CFStringTokenizerAdvanceToNextToken(tokens) != kCFStringTokenizerTokenNone) {
      CFRange range = CFStringTokenizerGetCurrentTokenRange(tokens);
      NSString *part = [[value substringWithRange:NSMakeRange(range.location, range.length)]
        stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
      if (part.length) width = MAX(width, mxp_text_width(part.UTF8String, size, font));
    }
    CFRelease(tokens);
    return width;
  }
}
