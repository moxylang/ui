#import "renderer.h"
#include "../gpu/scene.h"
#include "../svg/raster.h"
#include "../svg/assets.h"
#include <string.h>

static id<MTLTexture> svg_texture(MxRenderer *renderer, NSString *source, int inline_data,
                                 uint32_t width, uint32_t height, int fit, float w, float h) {
  const char *name = source.UTF8String;
  if (!name) return nil;
  MxTextureKey key = { .kind = MX_TEXTURE_VECTOR, .source = inline_data != 0,
    .name = name, .length = strlen(name), .width = width, .height = height, .mode = (uint32_t)fit };
  memcpy(&key.viewport[0], &w, sizeof(w));
  memcpy(&key.viewport[1], &h, sizeof(h));
  id<MTLTexture> texture = mx_cached_texture(renderer.spriteCache, &key);
  if (texture) return texture;

  size_t length = (size_t)width * height * 4;
  NSMutableData *pixels = [NSMutableData dataWithLength:length];
  NSString *path = inline_data ? source : mx_asset_path(source);
  const char *value = inline_data ? path.UTF8String : path.fileSystemRepresentation;
  if (!mx_svg_raster(value, inline_data, width, height, fit, w, h, pixels.mutableBytes, length))
    return nil;
  MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:
    MTLPixelFormatRGBA8Unorm width:width height:height mipmapped:NO];
  desc.storageMode = MTLStorageModeShared;
  texture = [renderer.device newTextureWithDescriptor:desc];
  if (texture) {
    [texture replaceRegion:MTLRegionMake2D(0, 0, width, height) mipmapLevel:0
                 withBytes:pixels.bytes bytesPerRow:width * 4];
    mx_store_sprite(renderer.spriteCache, &key, texture, (uint64_t)length + source.length);
  }
  return texture;
}

int mxp_svg_state(void *raw, const char *source, int inline_data, const MxSvgPaint *paint,
                  uint64_t *ticket) {
  if (ticket) *ticket = 0;
  if (!raw || !source || !paint || !mx_scene_image_visible(&paint->image)) return MX_IMAGE_FAILED;
  const float *rect = paint->image.rect, *clip = paint->image.clip, *transform = paint->transform;
  float width = rect[2], height = rect[3];
  if (!mx_svg_visible(rect, clip, transform))
    return MX_IMAGE_FAILED;
  MxRenderFrame *frame = raw;
  uint32_t pixels[2];
  mx_svg_size(width, height, frame->scale, transform, pixels);
  uint32_t w = pixels[0], h = pixels[1];
  int fit = paint->image.fit;
  float viewport[2];
  mx_svg_viewport(fit, width, height, viewport);
  id<MTLTexture> texture;
  int state = MX_IMAGE_READY;
  if (ticket) {
    const MxAsset *asset = mx_asset_request_svg(source, inline_data, w, h, fit,
      viewport[0], viewport[1], &state, ticket);
    if (!asset) return state;
    MxAnimationFrame decoded;
    texture = mx_asset_frame(asset, 0, &decoded) ? mx_asset_texture(frame->renderer, decoded) : nil;
    mx_asset_close(asset);
  } else {
    NSString *name = [NSString stringWithUTF8String:source];
    if (!name.length) return MX_IMAGE_FAILED;
    texture = svg_texture(frame->renderer, name, inline_data, w, h, fit, viewport[0], viewport[1]);
  }
  if (!texture) return state == MX_IMAGE_RESIZING ? MX_IMAGE_LOADING : MX_IMAGE_FAILED;
  MxInstance item;
  mx_scene_svg(&item, &paint->image, paint->tinted != 0, paint->tint, transform);
  [frame->renderer appendImage:item texture:texture];
  return state;
}

int mxp_svg(void *raw, const char *source, int inline_data, float x, float y,
             float width, float height, float cx, float cy, float cw, float ch, float radius,
             float opacity, int fit, int tinted, uint32_t tint, const float *transform) {
  MxSvgPaint paint = {
    .image = { .rect = {x, y, width, height}, .clip = {cx, cy, cw, ch},
      .radius = radius, .opacity = opacity, .fit = fit },
    .tinted = tinted, .tint = tint, .transform = transform,
  };
  return mxp_svg_state(raw, source, inline_data, &paint, NULL) == MX_IMAGE_READY;
}
