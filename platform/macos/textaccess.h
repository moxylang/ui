#ifndef MOXY_UI_MACOS_TEXTACCESS_H
#define MOXY_UI_MACOS_TEXTACCESS_H

#import <AppKit/AppKit.h>

@class MxAxLine;

MxAxLine *mx_mac_ax_line(long start, long end, long next, CGRect frame, CGRect clip, BOOL upstream,
  const char *text, void *shape);

@interface MxAxText : NSObject
- (instancetype)initWithLines:(NSArray<MxAxLine *> *)lines value:(NSString *)value;
- (NSInteger)lineForIndex:(NSUInteger)index upstream:(BOOL)upstream;
- (NSRange)rangeForLine:(NSInteger)line;
- (NSRange)rangeAtPoint:(NSPoint)point;
- (NSRange)visibleRange;
- (NSRect)frameForRange:(NSRange)range upstream:(BOOL)upstream;
- (NSRect)firstFrameForRange:(NSRange)range upstream:(BOOL)upstream actualRange:(NSRangePointer)actual;
@end

#endif
