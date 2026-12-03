#ifndef MOXY_UI_RENDERER_H
#define MOXY_UI_RENDERER_H

#import <Metal/Metal.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreVideo/CoreVideo.h>
#import <QuartzCore/CAMetalLayer.h>
#include <simd/simd.h>

#include "../platform.h"
#include "../gpu/scene.h"
#include "../svg/animation.h"

typedef struct {
  vector_float4 rect;
  vector_float4 clip;
  vector_float4 first;
  vector_float4 second;
  vector_float4 stroke;
  vector_float4 params;
  vector_float4 uv;
  vector_uint4 links;
} MxInstance;

@interface MxVideoTextures : NSObject
@property (readonly) id<MTLTexture> image;
@property (readonly) id<MTLTexture> chroma;
- (instancetype)initWithBuffer:(CVPixelBufferRef)buffer cache:(CVMetalTextureCacheRef)cache;
@end

@interface MxRenderer : NSObject
@property (readonly) id<MTLDevice> device;
@property (readonly) NSMutableDictionary *glyphs;
@property (readonly) MxGlyphAtlas *glyphAtlas;
@property (readonly) MxTextureCache *spriteCache;
@property BOOL displayP3;
- (instancetype)initWithDevice:(id<MTLDevice>)device format:(MTLPixelFormat)format;
- (void)beginFrame;
- (id<MTLCommandBuffer>)encode:(MTLRenderPassDescriptor *)pass viewport:(CGSize)logical;
- (BOOL)drawLayer:(CAMetalLayer *)layer viewport:(CGSize)logical scale:(float)scale
           token:(int)token callback:(MxFrame)draw;
- (void)append:(MxInstance)item page:(NSUInteger)page;
- (NSUInteger)appendEdge:(vector_float4)edge;
- (NSUInteger)edgeCount;
- (id<MTLTexture>)imageAtPath:(NSString *)path;
- (void)appendImage:(MxInstance)item texture:(id<MTLTexture>)texture;
- (void)appendVideo:(MxInstance)item textures:(MxVideoTextures *)textures;
- (id<MTLTexture>)glyphPage:(uint32_t)index;
- (CVMetalTextureCacheRef)videoCache;
- (id<MTLTexture>)surfaceTexture:(uint64_t)source revision:(uint64_t)revision
  pixels:(const uint8_t *)pixels width:(NSUInteger)width height:(NSUInteger)height stride:(NSUInteger)stride;
- (void)resetAtlas;
@end

typedef struct {
  __unsafe_unretained MxRenderer *renderer;
  float scale;
} MxRenderFrame;

vector_float4 mx_color(uint32_t rgba, float opacity);
CGColorSpaceRef mx_metal_color_space(int color_space) CF_RETURNS_RETAINED;
MxInstance mx_image_instance(const MxSurfacePaint *style, NSUInteger width, NSUInteger height);
id<MTLTexture> mx_asset_texture(MxRenderer *renderer, MxAnimationFrame decoded);
id<MTLTexture> mx_cached_texture(MxTextureCache *cache, const MxTextureKey *key);
void mx_store_sprite(MxTextureCache *cache, const MxTextureKey *key, id<MTLTexture> texture,
  uint64_t cost);
NSString *mx_asset_path(NSString *name);

#endif
