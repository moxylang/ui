#import "renderer.h"
#include "../gpu/scene.h"

@implementation MxVideoTextures {
  CVPixelBufferRef _buffer;
  CVMetalTextureRef _color;
  CVMetalTextureRef _uv;
}

- (instancetype)initWithBuffer:(CVPixelBufferRef)buffer cache:(CVMetalTextureCacheRef)cache {
  self = [super init];
  if (!self) return nil;
  _buffer = CVPixelBufferRetain(buffer);
  OSType format = CVPixelBufferGetPixelFormatType(buffer);
  if (format == kCVPixelFormatType_32BGRA) {
    CVReturn status = CVMetalTextureCacheCreateTextureFromImage(kCFAllocatorDefault,
      cache, buffer, NULL, MTLPixelFormatBGRA8Unorm,
      CVPixelBufferGetWidth(buffer), CVPixelBufferGetHeight(buffer), 0, &_color);
    if (status != kCVReturnSuccess) return nil;
  } else if ((format == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
              format == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange) &&
             CVPixelBufferGetPlaneCount(buffer) == 2) {
    CVReturn status = CVMetalTextureCacheCreateTextureFromImage(kCFAllocatorDefault,
      cache, buffer, NULL, MTLPixelFormatR8Unorm,
      CVPixelBufferGetWidthOfPlane(buffer, 0), CVPixelBufferGetHeightOfPlane(buffer, 0), 0, &_color);
    if (status != kCVReturnSuccess) return nil;
    status = CVMetalTextureCacheCreateTextureFromImage(kCFAllocatorDefault,
      cache, buffer, NULL, MTLPixelFormatRG8Unorm,
      CVPixelBufferGetWidthOfPlane(buffer, 1), CVPixelBufferGetHeightOfPlane(buffer, 1), 1, &_uv);
    if (status != kCVReturnSuccess) return nil;
    _chroma = CVMetalTextureGetTexture(_uv);
    if (!_chroma) return nil;
  } else {
    return nil;
  }
  _image = CVMetalTextureGetTexture(_color);
  return _image ? self : nil;
}

- (void)dealloc {
  if (_color) CFRelease(_color);
  if (_uv) CFRelease(_uv);
  if (_buffer) CVPixelBufferRelease(_buffer);
}

@end

int mxp_surface_rgba(void *raw, uint64_t source, uint64_t revision, const uint8_t *pixels,
  size_t length, int width, int height, int stride, const MxSurfacePaint *paint) {
  if (!raw || !source || !pixels || !mx_surface_rgba_size(width, height, stride, length) ||
      !mx_scene_image_visible(paint)) return 0;
  MxRenderFrame *frame = raw;
  id<MTLTexture> texture = [frame->renderer surfaceTexture:source revision:revision
    pixels:pixels width:width height:height stride:stride];
  if (!texture) return 0;
  [frame->renderer appendImage:mx_image_instance(paint, width, height) texture:texture];
  return 1;
}

static vector_float4 coefficients(CVPixelBufferRef buffer) {
  float kr = 0.2126f, kb = 0.0722f;
  CFTypeRef matrix = CVBufferCopyAttachment(buffer, kCVImageBufferYCbCrMatrixKey, NULL);
  if (matrix) {
    if (CFEqual(matrix, kCVImageBufferYCbCrMatrix_ITU_R_601_4)) {
      kr = 0.299f;
      kb = 0.114f;
    } else if (CFEqual(matrix, kCVImageBufferYCbCrMatrix_ITU_R_2020)) {
      kr = 0.2627f;
      kb = 0.0593f;
    }
    CFRelease(matrix);
  }
  float kg = 1 - kr - kb;
  return (vector_float4){2 * (1 - kr), -2 * kb * (1 - kb) / kg,
    -2 * kr * (1 - kr) / kg, 2 * (1 - kb)};
}

int mxp_surface_corevideo(void *raw, void *input, const MxSurfacePaint *paint) {
  if (!raw || !input || !mx_scene_image_visible(paint)) return 0;
  MxRenderFrame *frame = raw;
  CVPixelBufferRef buffer = input;
  CVMetalTextureCacheRef cache = [frame->renderer videoCache];
  if (!cache) return 0;
  MxVideoTextures *textures = [[MxVideoTextures alloc] initWithBuffer:buffer cache:cache];
  if (!textures) return 0;
  MxInstance item = mx_image_instance(paint, textures.image.width, textures.image.height);
  if (textures.chroma) {
    bool full = CVPixelBufferGetPixelFormatType(buffer) == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange;
    item.params.w = 7;
    item.second = full ? (vector_float4){0, 1, 1, 0}
      : (vector_float4){16.0f / 255, 255.0f / 219, 255.0f / 224, 0};
    item.stroke = coefficients(buffer);
  }
  [frame->renderer appendVideo:item textures:textures];
  return 1;
}
