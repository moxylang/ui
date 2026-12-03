#ifndef MOXY_UI_ACCESSIBILITY_H
#define MOXY_UI_ACCESSIBILITY_H

#import <AppKit/AppKit.h>
#import "textaccess.h"

@interface MxAccessible : NSAccessibilityElement
@property (weak) NSView *owner;
@property (weak) MxAccessible *parentNode;
@property (copy) NSArray<MxAccessible *> *childNodes;
@property CGRect bounds;
@property (copy) NSString *identifier;
@property (copy) NSString *name;
@property (copy) NSString *value;
@property int role;
@property BOOL focused;
@property BOOL focusable;
@property BOOL disabled;
@property NSRange selection;
@property NSUInteger caret;
@property MxAxText *textGeometry;
@property int (^action)(int command, const char *text, long start, long end);
@end

#endif
