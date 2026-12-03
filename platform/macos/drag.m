#import "drag.h"
#import "renderer.h"

NSDraggingItem *mx_drag_item(NSView *view, NSEvent *down, const char *text, const char *file) {
  if (!text && !file) return nil;
  NSPasteboardItem *payload = [NSPasteboardItem new];
  NSImage *image = [NSImage imageNamed:NSImageNameMultipleDocuments];
  if (text) {
    NSString *value = [NSString stringWithUTF8String:text];
    if (!value || ![payload setString:value forType:NSPasteboardTypeString]) return nil;
  }
  if (file) {
    NSString *name = [NSString stringWithUTF8String:file];
    if (!name.length) return nil;
    NSString *path = mx_asset_path(name.stringByExpandingTildeInPath);
    if (![NSFileManager.defaultManager fileExistsAtPath:path]) return nil;
    NSURL *url = [NSURL fileURLWithPath:path].absoluteURL;
    if (![payload setString:url.absoluteString forType:NSPasteboardTypeFileURL]) return nil;
    image = [NSWorkspace.sharedWorkspace iconForFile:url.path];
  }
  NSDraggingItem *item = [[NSDraggingItem alloc] initWithPasteboardWriter:payload];
  NSPoint at = [view convertPoint:down.locationInWindow fromView:nil];
  [item setDraggingFrame:NSMakeRect(at.x - 20, at.y - 20, 40, 40) contents:image];
  return item;
}

static NSArray<NSURL *> *dropped_files(NSPasteboard *board) {
  return [board readObjectsForClasses:@[NSURL.class]
                              options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
}

static int drop_types(NSView *view, int token, MxEvent event, id<NSDraggingInfo> sender, NSPoint at) {
  NSPasteboard *board = sender.draggingPasteboard;
  int offered = 0;
  if ((sender.draggingSourceOperationMask & NSDragOperationCopy) && NSPointInRect(at, view.bounds)) {
    if ([board canReadObjectForClasses:@[NSURL.class]
                               options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}])
      offered |= MX_ACCEPT_FILE;
    if ([board availableTypeFromArray:@[NSPasteboardTypeString]]) offered |= MX_ACCEPT_TEXT;
  }
  return offered & event(token, MX_DROP_OVER, at.x, at.y, 0, 0, offered, 0, NULL);
}

NSDragOperation mx_drop_over(NSView *view, int token, MxEvent event, id<NSDraggingInfo> sender) {
  NSPoint at = [view convertPoint:sender.draggingLocation fromView:nil];
  return drop_types(view, token, event, sender, at) ? NSDragOperationCopy : NSDragOperationNone;
}

BOOL mx_drop_receive(NSView *view, int token, MxEvent event, id<NSDraggingInfo> sender) {
  NSPasteboard *board = sender.draggingPasteboard;
  NSPoint at = [view convertPoint:sender.draggingLocation fromView:nil];
  int types = drop_types(view, token, event, sender, at);
  BOOL accepted = NO;
  if (types & MX_ACCEPT_FILE) {
    for (NSURL *file in dropped_files(board)) {
      if (file.fileURL && event(token, MX_DROP_FILE, at.x, at.y, 0, 0, 0, 0, file.path.UTF8String))
        accepted = YES;
    }
  }
  if (!accepted && (types & MX_ACCEPT_TEXT)) {
    NSString *text = [board stringForType:NSPasteboardTypeString];
    if (text) accepted = event(token, MX_DROP_TEXT, at.x, at.y, 0, 0, 0, 0, text.UTF8String) != 0;
  }
  event(token, MX_DROP_LEAVE, 0, 0, 0, 0, 0, 0, NULL);
  return accepted;
}
