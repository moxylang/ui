#ifndef MOXY_UI_MACOS_DRAG_H
#define MOXY_UI_MACOS_DRAG_H

#import <AppKit/AppKit.h>

#include "../platform.h"

NSDragOperation mx_drop_over(NSView *view, int token, MxEvent event, id<NSDraggingInfo> sender);
BOOL mx_drop_receive(NSView *view, int token, MxEvent event, id<NSDraggingInfo> sender);
NSDraggingItem *mx_drag_item(NSView *view, NSEvent *down, const char *text, const char *file);

#endif
