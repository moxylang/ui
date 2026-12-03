#import <Foundation/Foundation.h>
#import "font.h"

#include <stdlib.h>
#include <string.h>

static long *utf8_offsets(NSString *text) {
  const unsigned char *value = (const unsigned char *)text.UTF8String;
  if (!value) return NULL;
  long *offsets = calloc(text.length + 1, sizeof(*offsets));
  if (!offsets) return NULL;
  CFIndex index = 0;
  const unsigned char *byte = value;
  while (*byte) {
    int width = *byte < 0x80 ? 1 : *byte < 0xe0 ? 2 : *byte < 0xf0 ? 3 : 4;
    offsets[index++] = byte - value;
    if (width == 4) offsets[index++] = byte - value;
    byte += width;
  }
  offsets[index] = byte - value;
  return offsets;
}

static int compare_index(const void *left, const void *right) {
  CFIndex a = *(const CFIndex *)left, b = *(const CFIndex *)right;
  return (a > b) - (a < b);
}

static CFIndex cluster_end(const CFIndex *ordered, CFIndex count, CFIndex start, CFIndex end) {
  CFIndex left = 0, right = count;
  while (left < right) {
    CFIndex middle = left + (right - left) / 2;
    if (ordered[middle] <= start) left = middle + 1;
    else right = middle;
  }
  return left < count && ordered[left] < end ? ordered[left] : end;
}

static void inspect_run(CTRunRef run, float baseline, const long *bytes, CFIndex length,
                        MxGlyphEmit emit, void *context) {
  CTFontRef font = CFDictionaryGetValue(CTRunGetAttributes(run), kCTFontAttributeName);
  CFIndex count = CTRunGetGlyphCount(run);
  if (!font || count <= 0) return;
  CFIndex *orders = calloc((size_t)count, 2 * sizeof(*orders));
  if (!orders) return;
  CFIndex *indices = orders + count;
  CTRunGetStringIndices(run, CFRangeMake(0, 0), indices);
  memcpy(orders, indices, (size_t)count * sizeof(*indices));
  qsort(orders, (size_t)count, sizeof(*orders), compare_index);
  CFRange range = CTRunGetStringRange(run);
  CFIndex end = MIN(range.location + range.length, length);
  NSString *family = CFBridgingRelease(CTFontCopyFamilyName(font));
  const char *name = family.UTF8String;
  int rtl = (CTRunGetStatus(run) & kCTRunStatusRightToLeft) != 0;
  float size = CTFontGetSize(font);
  for (CFIndex i = 0; i < count; i++) {
    CFRange glyph_range = CFRangeMake(i, 1);
    CGGlyph glyph;
    CGPoint position;
    CGSize advance;
    CTRunGetGlyphs(run, glyph_range, &glyph);
    CTRunGetPositions(run, glyph_range, &position);
    CTRunGetAdvances(run, glyph_range, &advance);
    CGRect ink = CTFontGetBoundingRectsForGlyphs(font, kCTFontOrientationHorizontal,
      &glyph, NULL, 1);
    MxShapedGlyph result = {.id = glyph, .rtl = rtl, .start = -1, .end = -1,
      .x = position.x, .y = baseline - position.y, .size = size, .advance = advance.width};
    CFIndex index = indices[i];
    if (index >= range.location && index >= 0 && index < end) {
      result.start = bytes[index];
      result.end = bytes[cluster_end(orders, count, index, end)];
    }
    if (!CGRectIsEmpty(ink)) {
      result.left = result.x + CGRectGetMinX(ink);
      result.top = result.y - CGRectGetMaxY(ink);
      result.width = CGRectGetWidth(ink);
      result.height = CGRectGetHeight(ink);
    }
    emit(context, &result, name);
  }
  free(orders);
}

void mx_line_glyphs(CTLineRef line, CFStringRef text, MxGlyphEmit emit, void *context) {
  @autoreleasepool {
    long *bytes = utf8_offsets((__bridge NSString *)text);
    if (!bytes) return;
    CFIndex length = CFStringGetLength(text);
    CGFloat baseline = 0;
    CTLineGetTypographicBounds(line, &baseline, NULL, NULL);
    CFArrayRef runs = CTLineGetGlyphRuns(line);
    for (CFIndex i = 0; i < CFArrayGetCount(runs); i++) {
      CTRunRef run = CFArrayGetValueAtIndex(runs, i);
      inspect_run(run, baseline, bytes, length, emit, context);
    }
    free(bytes);
  }
}
