#import "textaccess.h"
#import "font.h"
#include <string.h>

typedef struct {
  NSRange range;
  CGRect frame;
} MxAxCell;

@interface MxAxLine : NSObject {
@public
  CTLineRef shaped;
}
@property long start, end, next;
@property NSRange range;
@property NSUInteger content;
@property CGRect frame, clip;
@property BOOL upstream;
@property NSData *cells;
- (NSData *)geometry;
- (CGRect)caretAt:(NSUInteger)index;
- (CGRect)frameForRange:(NSRange)range actualRange:(NSRangePointer)actual;
@end

@implementation MxAxLine
- (void)dealloc {
  if (shaped) CFRelease(shaped);
}

- (NSData *)geometry {
  if (_cells) return _cells;
  if (CGRectIsEmpty(self.clip) || (!shaped && self.content)) return nil;
  NSMutableData *data = [NSMutableData data];
  __block CFIndex first = -1;
  __block double left = 0;
  if (shaped) CTLineEnumerateCaretOffsets(shaped, ^(double x, CFIndex index, bool leading, bool *stop) {
    (void)leading;
    (void)stop;
    if (first < 0) { first = index; left = x; return; }
    CFIndex from = MIN(first, index), to = MAX(first, index) + 1;
    first = -1;
    if (from < 0 || (NSUInteger)to > self.content || x <= left) return;
    CGRect rect = CGRectMake(self.frame.origin.x + left, self.frame.origin.y, x - left,
      self.frame.size.height);
    rect = CGRectIntersection(rect, self.clip);
    if (CGRectIsEmpty(rect)) return;
    MxAxCell cell = {NSMakeRange(self.range.location + from, to - from), rect};
    [data appendBytes:&cell length:sizeof(cell)];
  });
  if (self.range.length > self.content) {
    CGFloat x = shaped ? CTLineGetOffsetForStringIndex(shaped, self.content, NULL) : 0;
    CGRect rect = CGRectMake(self.frame.origin.x + x, self.frame.origin.y, 4, self.frame.size.height);
    rect = CGRectIntersection(rect, self.clip);
    if (!CGRectIsEmpty(rect)) {
      MxAxCell newline = {NSMakeRange(self.range.location + self.content,
        self.range.length - self.content), rect};
      [data appendBytes:&newline length:sizeof(newline)];
    }
  }
  _cells = [data copy];
  return _cells;
}

- (CGRect)caretAt:(NSUInteger)index {
  if (CGRectIsEmpty(self.clip) || (!shaped && self.content)) return CGRectNull;
  NSUInteger local = MIN(index - self.range.location, self.content);
  CGFloat x = shaped ? CTLineGetOffsetForStringIndex(shaped, local, NULL) : 0;
  CGRect rect = CGRectMake(self.frame.origin.x + x, self.frame.origin.y, 1, self.frame.size.height);
  return CGRectIntersection(rect, self.clip);
}

- (CGRect)frameForRange:(NSRange)range actualRange:(NSRangePointer)actual {
  NSData *geometry = self.geometry;
  const MxAxCell *cells = geometry.bytes;
  CGRect result = CGRectNull;
  NSRange covered = NSMakeRange(NSNotFound, 0);
  for (NSUInteger i = 0; i < geometry.length / sizeof(*cells); i++) {
    if (!NSIntersectionRange(cells[i].range, range).length) continue;
    result = CGRectUnion(result, cells[i].frame);
    if (actual) covered = covered.location == NSNotFound ? cells[i].range : NSUnionRange(covered, cells[i].range);
  }
  if (actual) *actual = covered;
  return result;
}
@end

MxAxLine *mx_mac_ax_line(long start, long end, long next, CGRect frame, CGRect clip, BOOL upstream,
  const char *text, void *shape) {
  MxAxLine *line = [MxAxLine new];
  line.start = start;
  line.end = end;
  line.next = next;
  line.frame = frame;
  line.clip = text ? clip : CGRectNull;
  line.upstream = upstream;
  if (text && end > start && !CGRectIsEmpty(clip)) line->shaped = mx_mac_copy_editor_line(text, shape);
  return line;
}

// the line offsets come from Moxy's UTF-8 layout; AppKit queries in UTF-16.
static NSUInteger units(const unsigned char *bytes, long start, long end) {
  NSUInteger count = 0;
  for (long i = start; i < end; i++) {
    unsigned char byte = bytes[i];
    if ((byte & 0xc0) != 0x80) count += byte >= 0xf0 ? 2 : 1;
  }
  return count;
}

@implementation MxAxText {
  NSArray<MxAxLine *> *_lines;
  NSUInteger _length;
  NSInteger _upstream;
}

- (instancetype)initWithLines:(NSArray<MxAxLine *> *)lines value:(NSString *)value {
  if (!lines.count || !value) return nil;
  if (!(self = [super init])) return nil;
  const unsigned char *bytes = (const unsigned char *)value.UTF8String;
  if (!bytes) return nil;
  long length = (long)strlen((const char *)bytes);
  long previous = 0;
  NSUInteger offset = 0;
  _upstream = NSNotFound;
  for (NSUInteger i = 0; i < lines.count; i++) {
    MxAxLine *line = lines[i];
    if (line.start != previous || line.end < line.start || line.next < line.end || line.next > length)
      return nil;
    NSUInteger content = units(bytes, line.start, line.end);
    NSUInteger total = content + units(bytes, line.end, line.next);
    line.content = content;
    line.range = NSMakeRange(offset, total);
    offset += total;
    previous = line.next;
    if (line.upstream) _upstream = (NSInteger)i;
  }
  if (previous != length || offset != value.length) return nil;
  _lines = [lines copy];
  _length = offset;
  return self;
}

- (NSInteger)lineForIndex:(NSUInteger)index upstream:(BOOL)upstream {
  if (index > _length) return NSNotFound;
  if (upstream && _upstream != NSNotFound && NSMaxRange(_lines[_upstream].range) == index) return _upstream;
  NSUInteger low = 0, high = _lines.count;
  while (low + 1 < high) {
    NSUInteger mid = low + (high - low) / 2;
    if (_lines[mid].range.location <= index) low = mid;
    else high = mid;
  }
  return (NSInteger)low;
}

- (NSRange)rangeForLine:(NSInteger)line {
  return line >= 0 && (NSUInteger)line < _lines.count ? _lines[line].range : NSMakeRange(NSNotFound, 0);
}

- (NSRange)rangeAtPoint:(NSPoint)point {
  for (MxAxLine *line in _lines) {
    if (!CGRectContainsPoint(line.clip, point) || point.y < CGRectGetMinY(line.frame) ||
        point.y >= CGRectGetMaxY(line.frame)) continue;
    NSData *geometry = line.geometry;
    const MxAxCell *cells = geometry.bytes;
    for (NSUInteger i = 0; i < geometry.length / sizeof(*cells); i++)
      if (CGRectContainsPoint(cells[i].frame, point)) return cells[i].range;
  }
  return NSMakeRange(NSNotFound, 0);
}

- (NSRange)visibleRange {
  NSRange result = NSMakeRange(NSNotFound, 0);
  for (MxAxLine *line in _lines) {
    NSData *geometry = line.geometry;
    const MxAxCell *cells = geometry.bytes;
    NSUInteger count = geometry.length / sizeof(*cells);
    if (!count && !line.range.length && !CGRectIsEmpty([line caretAt:line.range.location])) {
      result = result.location == NSNotFound ? line.range : NSUnionRange(result, line.range);
    }
    for (NSUInteger i = 0; i < count; i++)
      result = result.location == NSNotFound ? cells[i].range : NSUnionRange(result, cells[i].range);
  }
  return result;
}

- (NSRect)frameForRange:(NSRange)range upstream:(BOOL)upstream {
  if (range.location > _length || range.length > _length - range.location) return CGRectNull;
  NSInteger first = [self lineForIndex:range.location upstream:!range.length && upstream];
  if (!range.length) return [_lines[first] caretAt:range.location];
  NSInteger last = [self lineForIndex:NSMaxRange(range) - 1 upstream:NO];
  CGRect result = CGRectNull;
  for (NSInteger i = first; i <= last; i++)
    result = CGRectUnion(result, [_lines[i] frameForRange:range actualRange:NULL]);
  return result;
}

- (NSRect)firstFrameForRange:(NSRange)range upstream:(BOOL)upstream actualRange:(NSRangePointer)actual {
  if (actual) *actual = NSMakeRange(NSNotFound, 0);
  if (range.location > _length || range.length > _length - range.location) return CGRectNull;
  NSInteger first = [self lineForIndex:range.location upstream:!range.length && upstream];
  MxAxLine *line = _lines[first];
  if (range.length) return [line frameForRange:range actualRange:actual];
  CGRect rect = [line caretAt:range.location];
  if (actual && !CGRectIsEmpty(rect)) *actual = range;
  return rect;
}
@end
