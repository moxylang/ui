#import "accessibility.h"
#include "../platform.h"

static NSUInteger utf8_offset(NSString *text, NSUInteger index) {
  if (index < text.length && index > 0 && CFStringIsSurrogateLowCharacter([text characterAtIndex:index]))
    index--;
  return [[text substringToIndex:index] lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
}

@implementation MxAccessible

- (BOOL)isAccessibilityElement { return YES; }
- (id)accessibilityParent { return self.parentNode ?: (id)self.owner; }
- (NSArray *)accessibilityChildren { return self.childNodes ?: @[]; }
- (NSString *)accessibilityIdentifier { return self.identifier; }
- (NSString *)accessibilityLabel { return self.name; }
- (NSString *)accessibilityHelp { return self.role == MX_ROLE_DIALOG ? self.value : nil; }
- (BOOL)isAccessibilityModal { return self.role == MX_ROLE_DIALOG; }
- (BOOL)isAccessibilityEnabled { return !self.disabled; }
- (BOOL)isAccessibilityFocused { return self.focused; }
- (BOOL)accessibilityPerformPress { return !self.disabled && self.action(MX_AX_PRESS, NULL, 0, 0); }
- (BOOL)accessibilityPerformIncrement { return !self.disabled && self.action(MX_AX_INCREMENT, NULL, 0, 0); }
- (BOOL)accessibilityPerformDecrement { return !self.disabled && self.action(MX_AX_DECREMENT, NULL, 0, 0); }

- (void)setAccessibilityFocused:(BOOL)focused {
  if (focused && !self.disabled && self.focusable && self.action(MX_AX_FOCUS, NULL, 0, 0)) {
    [self.owner.window makeKeyAndOrderFront:nil];
  }
}

- (id)accessibilityValue {
  if (self.role == MX_ROLE_DIALOG) return nil;
  if (self.role == MX_ROLE_CHECKBOX) return @([self.value boolValue]);
  if (self.role == MX_ROLE_SLIDER) return @([self.value doubleValue]);
  return self.value;
}

- (void)setAccessibilityValue:(id)value {
  if (self.disabled) return;
  if (mx_editable_text(self.role) && [value isKindOfClass:[NSString class]]) {
    self.action(MX_AX_REPLACE_TEXT, [value UTF8String], 0, 0);
  } else if (self.role == MX_ROLE_SLIDER && [value isKindOfClass:[NSNumber class]]) {
    NSString *number = [value stringValue];
    self.action(MX_AX_SET_VALUE, number.UTF8String, 0, 0);
  }
}

- (id)accessibilityMinValue { return self.role == MX_ROLE_SLIDER ? @0 : nil; }
- (id)accessibilityMaxValue { return self.role == MX_ROLE_SLIDER ? @1 : nil; }
- (NSInteger)accessibilityNumberOfCharacters { return self.value.length; }
- (NSRange)accessibilitySelectedTextRange { return self.selection; }
- (NSString *)accessibilitySelectedText {
  return NSMaxRange(self.selection) <= self.value.length
    ? [self.value substringWithRange:self.selection] : @"";
}

- (NSString *)accessibilityStringForRange:(NSRange)range {
  if (range.location > self.value.length || range.length > self.value.length - range.location) return nil;
  return [self.value substringWithRange:range];
}

- (NSInteger)accessibilityLineForIndex:(NSInteger)index {
  NSString *text = self.value;
  if (index < 0 || (NSUInteger)index > text.length) return NSNotFound;
  if (self.textGeometry) return [self.textGeometry lineForIndex:index upstream:NO];
  NSInteger line = 0;
  NSUInteger at = 0;
  while (at < text.length) {
    NSUInteger end, contents;
    [text getLineStart:NULL end:&end contentsEnd:&contents forRange:NSMakeRange(at, 0)];
    if ((NSUInteger)index < end || ((NSUInteger)index == end && end == text.length && contents == end))
      return line;
    at = end;
    line++;
  }
  return line;
}

- (NSRange)accessibilityRangeForLine:(NSInteger)line {
  if (line < 0) return NSMakeRange(NSNotFound, 0);
  if (self.textGeometry) return [self.textGeometry rangeForLine:line];
  NSString *text = self.value;
  NSUInteger at = 0;
  while (line > 0 && at < text.length) {
    NSUInteger end, contents;
    [text getLineStart:NULL end:&end contentsEnd:&contents forRange:NSMakeRange(at, 0)];
    if (end == text.length && contents == end) return NSMakeRange(NSNotFound, 0);
    at = end;
    line--;
  }
  if (line != 0) return NSMakeRange(NSNotFound, 0);
  return at == text.length ? NSMakeRange(at, 0) : [text lineRangeForRange:NSMakeRange(at, 0)];
}

- (NSInteger)accessibilityInsertionPointLineNumber {
  if (self.textGeometry) return [self.textGeometry lineForIndex:self.caret upstream:YES];
  return [self accessibilityLineForIndex:(NSInteger)self.caret];
}

- (NSRange)accessibilityVisibleCharacterRange {
  return self.textGeometry ? self.textGeometry.visibleRange : NSMakeRange(NSNotFound, 0);
}

- (NSRange)accessibilityRangeForIndex:(NSInteger)index {
  if (index < 0 || (NSUInteger)index >= self.value.length) return NSMakeRange(NSNotFound, 0);
  return [self.value rangeOfComposedCharacterSequenceAtIndex:index];
}

- (NSRange)accessibilityRangeForPosition:(NSPoint)point {
  NSView *owner = self.owner;
  if (!self.textGeometry || !owner.window) return NSMakeRange(NSNotFound, 0);
  NSPoint local = [owner convertPoint:[owner.window convertPointFromScreen:point] fromView:nil];
  return [self.textGeometry rangeAtPoint:local];
}

- (NSRect)accessibilityFrameForRange:(NSRange)range {
  NSView *owner = self.owner;
  if (!self.textGeometry || !owner.window) return NSZeroRect;
  NSRect rect = [self.textGeometry frameForRange:range upstream:range.location == self.caret];
  return CGRectIsEmpty(rect) ? NSZeroRect : NSAccessibilityFrameInView(owner, rect);
}

- (void)setAccessibilitySelectedTextRange:(NSRange)range {
  if (self.disabled || !mx_editable_text(self.role) || range.location > self.value.length ||
      range.length > self.value.length - range.location) return;
  NSUInteger start = utf8_offset(self.value, range.location);
  NSUInteger end = utf8_offset(self.value, NSMaxRange(range));
  self.action(MX_AX_SELECT_TEXT, NULL, (long)start, (long)end);
}

- (NSString *)accessibilityRole {
  switch (self.role) {
    case MX_ROLE_LABEL: return NSAccessibilityStaticTextRole;
    case MX_ROLE_BUTTON: return NSAccessibilityButtonRole;
    case MX_ROLE_CHECKBOX: return NSAccessibilityCheckBoxRole;
    case MX_ROLE_SLIDER: return NSAccessibilitySliderRole;
    case MX_ROLE_TEXT_FIELD: return NSAccessibilityTextFieldRole;
    case MX_ROLE_TEXT_AREA: return NSAccessibilityTextAreaRole;
    case MX_ROLE_IMAGE: return NSAccessibilityImageRole;
    case MX_ROLE_DIALOG: return NSAccessibilityGroupRole;
    default: return NSAccessibilityUnknownRole;
  }
}

- (NSString *)accessibilitySubrole {
  return self.role == MX_ROLE_DIALOG ? NSAccessibilityDialogSubrole : [super accessibilitySubrole];
}

- (NSString *)accessibilityRoleDescription {
  if (self.role == MX_ROLE_DIALOG)
    return NSAccessibilityRoleDescription(NSAccessibilityWindowRole, NSAccessibilityDialogSubrole);
  return [super accessibilityRoleDescription];
}

- (BOOL)isAccessibilitySelectorAllowed:(SEL)selector {
  if (selector == @selector(isAccessibilityModal)) return self.role == MX_ROLE_DIALOG;
  if (selector == @selector(accessibilityPerformPress)) return self.role == MX_ROLE_BUTTON || self.role == MX_ROLE_CHECKBOX;
  if (selector == @selector(accessibilityPerformIncrement) ||
      selector == @selector(accessibilityPerformDecrement) ||
      selector == @selector(accessibilityMinValue) ||
      selector == @selector(accessibilityMaxValue)) return self.role == MX_ROLE_SLIDER;
  if (selector == @selector(setAccessibilityValue:)) return mx_editable_text(self.role) || self.role == MX_ROLE_SLIDER;
  if (selector == @selector(accessibilitySelectedTextRange) ||
      selector == @selector(setAccessibilitySelectedTextRange:) ||
      selector == @selector(accessibilitySelectedText) ||
      selector == @selector(accessibilityStringForRange:) ||
      selector == @selector(accessibilityLineForIndex:) ||
      selector == @selector(accessibilityRangeForLine:) ||
      selector == @selector(accessibilityInsertionPointLineNumber) ||
      selector == @selector(accessibilityVisibleCharacterRange) ||
      selector == @selector(accessibilityRangeForIndex:) ||
      selector == @selector(accessibilityRangeForPosition:) ||
      selector == @selector(accessibilityFrameForRange:) ||
      selector == @selector(accessibilityNumberOfCharacters)) return mx_editable_text(self.role);
  if (selector == @selector(setAccessibilityFocused:)) return self.focusable;
  return [super isAccessibilitySelectorAllowed:selector];
}

- (NSRect)accessibilityFrame {
  return [self.owner.window convertRectToScreen:[self.owner convertRect:self.bounds toView:nil]];
}

- (id)accessibilityHitTest:(NSPoint)point {
  if (self.role != MX_ROLE_DIALOG) return [super accessibilityHitTest:point];
  for (MxAccessible *child in self.childNodes.reverseObjectEnumerator) {
    if (NSPointInRect(point, child.accessibilityFrame)) return [child accessibilityHitTest:point] ?: child;
  }
  return self;
}
@end
