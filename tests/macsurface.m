#import <Foundation/Foundation.h>
#import <CoreVideo/CoreVideo.h>
#import <ImageIO/ImageIO.h>
#include "../platform/platform.h"
#include <assert.h>
#include <stdbool.h>
#include <string.h>

static CVPixelBufferRef pixels(OSType format) {
  NSDictionary *properties = @{
    (__bridge NSString *)kCVPixelBufferIOSurfacePropertiesKey: @{},
    (__bridge NSString *)kCVPixelBufferMetalCompatibilityKey: @YES,
  };
  CVPixelBufferRef buffer = NULL;
  assert(CVPixelBufferCreate(kCFAllocatorDefault, 16, 16, format,
    (__bridge CFDictionaryRef)properties, &buffer) == kCVReturnSuccess);
  return buffer;
}

static CVPixelBufferRef bgra(void) {
  CVPixelBufferRef buffer = pixels(kCVPixelFormatType_32BGRA);
  assert(CVPixelBufferLockBaseAddress(buffer, 0) == kCVReturnSuccess);
  uint8_t *data = CVPixelBufferGetBaseAddress(buffer);
  size_t stride = CVPixelBufferGetBytesPerRow(buffer);
  const uint8_t sample[] = {220, 56, 16, 255};
  for (size_t y = 0; y < 16; y++)
    for (size_t x = 0; x < 16; x++) memcpy(data + y * stride + x * 4, sample, 4);
  assert(CVPixelBufferUnlockBaseAddress(buffer, 0) == kCVReturnSuccess);
  return buffer;
}

static CVPixelBufferRef nv12(OSType format, uint8_t y, uint8_t cb, uint8_t cr, CFStringRef matrix) {
  CVPixelBufferRef buffer = pixels(format);
  assert(CVPixelBufferLockBaseAddress(buffer, 0) == kCVReturnSuccess);
  uint8_t *luma = CVPixelBufferGetBaseAddressOfPlane(buffer, 0);
  uint8_t *chroma = CVPixelBufferGetBaseAddressOfPlane(buffer, 1);
  size_t stride_y = CVPixelBufferGetBytesPerRowOfPlane(buffer, 0);
  size_t stride_c = CVPixelBufferGetBytesPerRowOfPlane(buffer, 1);
  for (size_t row = 0; row < 16; row++) memset(luma + row * stride_y, y, 16);
  for (size_t row = 0; row < 8; row++) {
    uint8_t *line = chroma + row * stride_c;
    for (size_t x = 0; x < 8; x++) {
      line[x * 2] = cb;
      line[x * 2 + 1] = cr;
    }
  }
  assert(CVPixelBufferUnlockBaseAddress(buffer, 0) == kCVReturnSuccess);
  CVBufferSetAttachment(buffer, kCVImageBufferYCbCrMatrixKey, matrix, kCVAttachmentMode_ShouldPropagate);
  return buffer;
}

static void draw(int token, void *frame, float width, float height, double time) {
  (void)token;
  (void)time;
  MxSurfacePaint style = { .rect = {0, 0, width / 4, height}, .clip = {0, 0, width, height},
    .opacity = 1, .fit = 1 };
  CVPixelBufferRef frames[] = {
    bgra(),
    nv12(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, 81, 90, 240,
      kCVImageBufferYCbCrMatrix_ITU_R_601_4),
    nv12(kCVPixelFormatType_420YpCbCr8BiPlanarFullRange, 150, 20, 20,
      kCVImageBufferYCbCrMatrix_ITU_R_709_2),
    nv12(kCVPixelFormatType_420YpCbCr8BiPlanarFullRange, 110, 128, 200,
      kCVImageBufferYCbCrMatrix_ITU_R_2020),
  };
  for (size_t i = 0; i < sizeof(frames) / sizeof(frames[0]); i++) {
    style.rect[0] = i * width / 4;
    assert(mxp_surface_corevideo(frame, frames[i], &style));
    // Each producer can release its buffer once it has been submitted.
    CVPixelBufferRelease(frames[i]);
  }
}

static bool pixel_matches(CGImageRef image, CFStringRef profile, size_t x,
  int r, int g, int b, int alpha) {
  CGImageRef pixel = CGImageCreateWithImageInRect(image, CGRectMake(x, 16, 1, 1));
  assert(pixel);
  uint8_t rgba[4] = {0};
  CGColorSpaceRef space = CGColorSpaceCreateWithName(profile);
  CGContextRef canvas = CGBitmapContextCreate(rgba, 1, 1, 8, 4, space,
    kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
  assert(canvas);
  CGContextDrawImage(canvas, CGRectMake(0, 0, 1, 1), pixel);
  bool matches = abs(r - rgba[0]) <= 3 && abs(g - rgba[1]) <= 3 &&
    abs(b - rgba[2]) <= 3 && rgba[3] == alpha;
  CGContextRelease(canvas);
  CGColorSpaceRelease(space);
  CGImageRelease(pixel);
  if (!matches) fprintf(stderr, "pixel %zu: %u %u %u %u\n", x, rgba[0], rgba[1], rgba[2], rgba[3]);
  return matches;
}

static void expect_pixel(CGImageRef image, size_t x, int r, int g, int b) {
  assert(pixel_matches(image, kCGColorSpaceSRGB, x, r, g, b, 255));
}

static void draw_gamut(int token, void *frame, float width, float height, double time) {
  (void)token;
  (void)time;
  mxp_quad(frame, 0, 0, 32, height, 0, 0, width, height,
    0xff0000ff, 0xff0000ff, 0, 0, 0, 1, 0);
  MxSurfacePaint style = {.rect = {32, 0, 32, height}, .clip = {0, 0, width, height},
    .opacity = 1, .fit = 1};
  const uint8_t red[] = {255, 0, 0, 255};
  const uint8_t translucent[] = {128, 0, 0, 128};
  mxp_surface_rgba(frame, 1, 1, red, sizeof(red), 1, 1, 4, &style);
  style.rect[0] = 64;
  mxp_surface_rgba(frame, 2, 1, translucent, sizeof(translucent), 1, 1, 4, &style);
}

static bool check_gamut(NSURL *url) {
  if (!mxp_snapshot_color_space(url.fileSystemRepresentation, 96, 32, MX_COLOR_DISPLAY_P3, draw_gamut))
    return false;
  CGImageSourceRef source = CGImageSourceCreateWithURL((__bridge CFURLRef)url, NULL);
  if (!source) return false;
  CGImageRef image = CGImageSourceCreateImageAtIndex(source, 0, NULL);
  CFRelease(source);
  if (!image) return false;
  CFStringRef profile = CGColorSpaceGetName(CGImageGetColorSpace(image));
  bool passed = profile && CFEqual(profile, kCGColorSpaceDisplayP3) &&
    pixel_matches(image, profile, 16, 255, 0, 0, 255) &&
    pixel_matches(image, profile, 48, 234, 51, 35, 255) &&
    pixel_matches(image, profile, 80, 117, 25, 18, 128);
  CGImageRelease(image);
  return passed;
}

int main(void) {
  @autoreleasepool {
    NSString *name = [NSUUID.UUID.UUIDString stringByAppendingPathExtension:@"png"];
    NSString *path = [NSTemporaryDirectory() stringByAppendingPathComponent:name];
    NSURL *url = [NSURL fileURLWithPath:path];
    assert(mxp_snapshot(path.fileSystemRepresentation, 128, 32, draw));
    CGImageSourceRef source = CGImageSourceCreateWithURL((__bridge CFURLRef)url, NULL);
    assert(source);
    CGImageRef image = CGImageSourceCreateImageAtIndex(source, 0, NULL);
    assert(image);
    expect_pixel(image, 16, 16, 56, 220);
    expect_pixel(image, 48, 254, 0, 0);
    expect_pixel(image, 80, 0, 221, 0);
    expect_pixel(image, 112, 216, 69, 110);
    CGImageRelease(image);
    CFRelease(source);
    bool wide = check_gamut(url);
    assert([NSFileManager.defaultManager removeItemAtURL:url error:NULL]);
    if (!wide) {
      fputs("Display P3 PNG or GPU texture conversion failed.\n", stderr);
      return 1;
    }
    puts("Metal snapshots preserved Display P3 colors, an sRGB texture, and premultiplied alpha.");
  }
}
