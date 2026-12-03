#import <AppKit/AppKit.h>
#import <ImageIO/ImageIO.h>
#include "../platform.h"

NSWindow *mx_mac_window(int token);

BOOL mx_mac_copy_png(NSPasteboard *board, NSData *png) {
  if (!png.length || png.length > MX_CLIPBOARD_LIMIT) return NO;
  NSPasteboardItem *item = [NSPasteboardItem new];
  if (![item setData:png forType:NSPasteboardTypePNG]) return NO;
  [board clearContents];
  return [board writeObjects:@[item]];
}

NSData *mx_mac_paste_png(NSPasteboard *board) {
  NSData *png = [board dataForType:NSPasteboardTypePNG];
  if (png.length) return png.length <= MX_CLIPBOARD_LIMIT ? png : nil;
  NSData *tiff = [board dataForType:NSPasteboardTypeTIFF];
  if (!tiff.length || tiff.length > MX_CLIPBOARD_LIMIT) return nil;

  CGImageSourceRef source = CGImageSourceCreateWithData((__bridge CFDataRef)tiff, NULL);
  if (!source) return nil;
  NSDictionary *properties = CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(source, 0, NULL));
  NSUInteger width = [properties[(__bridge NSString *)kCGImagePropertyPixelWidth] unsignedIntegerValue];
  NSUInteger height = [properties[(__bridge NSString *)kCGImagePropertyPixelHeight] unsignedIntegerValue];
  CGImageRef image = NULL;
  if (width && height && width <= 8192 && height <= 8192 && width * height <= 4096u * 4096u)
    image = CGImageSourceCreateImageAtIndex(source, 0, NULL);
  CFRelease(source);
  if (!image) return nil;

  NSMutableData *result = [NSMutableData new];
  CGImageDestinationRef destination = CGImageDestinationCreateWithData(
    (__bridge CFMutableDataRef)result, CFSTR("public.png"), 1, NULL);
  BOOL encoded = NO;
  if (destination) {
    CGImageDestinationAddImage(destination, image, NULL);
    encoded = CGImageDestinationFinalize(destination);
    CFRelease(destination);
  }
  CGImageRelease(image);
  return encoded && result.length <= MX_CLIPBOARD_LIMIT ? result : nil;
}

int mxp_image_clipboard(int token, int request, const uint8_t *png, size_t length,
                        MxClipboardResult complete) {
  if (!mx_mac_window(token) || !complete) return 0;
  NSPasteboard *board = NSPasteboard.generalPasteboard;
  if (png) {
    if (!length || length > MX_CLIPBOARD_LIMIT) return 0;
    NSData *bytes = [NSData dataWithBytes:png length:length];
    complete(request, mx_mac_copy_png(board, bytes) ? MX_CLIP_PNG : MX_CLIP_DENIED, NULL, 0);
  } else {
    NSData *data = mx_mac_paste_png(board);
    complete(request, data ? MX_CLIP_PNG : MX_CLIP_EMPTY, data.bytes, data.length);
  }
  return 1;
}

void mxp_cancel_image_clipboard(int request) { (void)request; }
