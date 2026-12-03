#import "renderer.h"
#import <ImageIO/ImageIO.h>

static BOOL write_png(NSString *path, id<MTLTexture> texture, CGColorSpaceRef space) {
  size_t width = texture.width;
  size_t height = texture.height;
  size_t stride = width * 4;
  NSMutableData *bytes = [NSMutableData dataWithLength:stride * height];
  [texture getBytes:bytes.mutableBytes bytesPerRow:stride
         fromRegion:MTLRegionMake2D(0, 0, width, height) mipmapLevel:0];
  CGDataProviderRef provider = CGDataProviderCreateWithCFData((__bridge CFDataRef)bytes);
  CGImageRef image = CGImageCreate(width, height, 8, 32, stride, space,
    kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst, provider, NULL,
    false, kCGRenderingIntentDefault);
  CGDataProviderRelease(provider);
  if (!image) return NO;

  NSURL *url = [NSURL fileURLWithPath:path];
  CGImageDestinationRef writer = CGImageDestinationCreateWithURL(
    (__bridge CFURLRef)url, CFSTR("public.png"), 1, NULL);
  BOOL result = NO;
  if (writer) {
    CGImageDestinationAddImage(writer, image, NULL);
    result = CGImageDestinationFinalize(writer);
    CFRelease(writer);
  }
  CGImageRelease(image);
  return result;
}

int mxp_snapshot_color_space(const char *path, int width, int height, int color_space, MxFrame draw) {
  if (!path || !draw || width <= 0 || height <= 0 || width > 8192 || height > 8192) return 0;

  @autoreleasepool {
    NSString *name = [NSString stringWithUTF8String:path];
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    id profile = CFBridgingRelease(mx_metal_color_space(color_space));
    if (!name.length || !device || !profile) return 0;
    MTLPixelFormat format = MTLPixelFormatBGRA8Unorm;
    MxRenderer *renderer = [[MxRenderer alloc] initWithDevice:device format:format];
    if (!renderer) return 0;
    renderer.displayP3 = color_space == MX_COLOR_DISPLAY_P3;

    MTLTextureDescriptor *desc = [MTLTextureDescriptor
      texture2DDescriptorWithPixelFormat:format width:width height:height mipmapped:NO];
    desc.usage = MTLTextureUsageRenderTarget;
    desc.storageMode = MTLStorageModeShared;
    id<MTLTexture> texture = [device newTextureWithDescriptor:desc];
    if (!texture) return 0;

    MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
    MTLRenderPassColorAttachmentDescriptor *color = pass.colorAttachments[0];
    color.texture = texture;
    color.loadAction = MTLLoadActionClear;
    color.storeAction = MTLStoreActionStore;
    color.clearColor = MTLClearColorMake(0, 0, 0, 0);
    [renderer beginFrame];
    MxRenderFrame frame = {renderer, 1};
    draw(0, &frame, width, height, 0);
    id<MTLCommandBuffer> command = [renderer encode:pass viewport:CGSizeMake(width, height)];
    [command commit];
    [command waitUntilCompleted];
    return command.status == MTLCommandBufferStatusCompleted &&
      write_png(name, texture, (__bridge CGColorSpaceRef)profile);
  }
}

int mxp_snapshot(const char *path, int width, int height, MxFrame draw) {
  return mxp_snapshot_color_space(path, width, height, MX_COLOR_SRGB, draw);
}
