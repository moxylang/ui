#import "renderer.h"
#import "shader.h"
#include "../svg/assets.h"
#include "../gpu/pathtiles.h"
#import <ImageIO/ImageIO.h>
#import <QuartzCore/QuartzCore.h>

typedef struct {
  NSUInteger start, count, page;
} MxBatch;

typedef struct {
  MxInstance item;
  NSUInteger page;
} MxLayerItem;

typedef struct {
  __unsafe_unretained MxRenderer *renderer;
  MxInstance item;
  NSUInteger start;
} MxPathDraw;

_Static_assert(sizeof(MxInstance) == 128, "scene instance ABI");
_Static_assert(sizeof(MxShapePaint) == 108, "scene shape ABI");
_Static_assert(sizeof(MxSurfacePaint) == 64, "scene image ABI");

static void mx_append_tiles(void *context, const MxPathTile *tiles, size_t count,
  const void *edges, size_t edge_count);

enum { image_page = 1u << 30, video_page = 1u << 31, buffered_frames = 3 };

CGColorSpaceRef mx_metal_color_space(int color_space) {
  switch (color_space) {
    case MX_COLOR_SRGB: return CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    case MX_COLOR_DISPLAY_P3: return CGColorSpaceCreateWithName(kCGColorSpaceDisplayP3);
    default: return NULL;
  }
}

@interface MxBuffers : NSObject
@property id<MTLBuffer> instances;
@property id<MTLBuffer> edges;
@end

@implementation MxBuffers
@end

static id<MTLBuffer> mx_upload(id<MTLDevice> device, id<MTLBuffer> buffer, NSData *data) {
  if (buffer.length < data.length) {
    NSUInteger size = MAX(4096, buffer.length * 2);
    if (size < data.length || size > device.maxBufferLength) size = data.length;
    buffer = [device newBufferWithLength:size options:MTLResourceStorageModeShared];
  }
  if (buffer) memcpy(buffer.contents, data.bytes, data.length);
  return buffer;
}

static CGContextRef mx_read_bitmap(NSString *path) {
  CGImageSourceRef source = CGImageSourceCreateWithURL(
    (__bridge CFURLRef)[NSURL fileURLWithPath:path], NULL);
  if (!source) return NULL;
  NSDictionary *options = @{
    (__bridge NSString *)kCGImageSourceCreateThumbnailFromImageAlways: @YES,
    (__bridge NSString *)kCGImageSourceCreateThumbnailWithTransform: @YES,
    (__bridge NSString *)kCGImageSourceThumbnailMaxPixelSize: @4096,
  };
  CGImageRef image = CGImageSourceCreateThumbnailAtIndex(source, 0, (__bridge CFDictionaryRef)options);
  CFRelease(source);
  if (!image) return NULL;
  size_t width = CGImageGetWidth(image);
  size_t height = CGImageGetHeight(image);
  CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef bitmap = CGBitmapContextCreate(NULL, width, height, 8, width * 4, space,
                                             kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
  CGColorSpaceRelease(space);
  if (bitmap) CGContextDrawImage(bitmap, CGRectMake(0, 0, width, height), image);
  CGImageRelease(image);
  return bitmap;
}

static id<MTLTexture> mx_rgba_texture(id<MTLDevice> device, NSUInteger width, NSUInteger height,
  const uint8_t *pixels, NSUInteger stride) {
  MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
    width:width height:height mipmapped:NO];
  desc.storageMode = MTLStorageModeShared;
  desc.usage = MTLTextureUsageShaderRead;
  id<MTLTexture> texture = [device newTextureWithDescriptor:desc];
  [texture replaceRegion:MTLRegionMake2D(0, 0, width, height) mipmapLevel:0
               withBytes:pixels bytesPerRow:stride];
  return texture;
}

static void mx_release_texture_reference(const void *value) {
  id texture = CFBridgingRelease(value);
  (void)texture;
}

id<MTLTexture> mx_cached_texture(MxTextureCache *cache, const MxTextureKey *key) {
  return (__bridge id<MTLTexture>)mx_texture_cache_get(cache, key);
}

static void mx_store_texture(MxTextureCache *cache, const MxTextureKey *key, id<MTLTexture> texture,
  uint64_t cost, size_t limit) {
  if (!texture) return;
  const void *reference = (__bridge_retained void *)texture;
  if (!mx_texture_cache_insert(cache, key, reference, cost)) {
    mx_release_texture_reference(reference);
    return;
  }
  mx_texture_cache_trim(cache, limit, 64 * 1024 * 1024);
}

void mx_store_sprite(MxTextureCache *cache, const MxTextureKey *key, id<MTLTexture> texture,
  uint64_t cost) {
  mx_store_texture(cache, key, texture, cost, 256);
}

void mx_image_path(const char *path, void *context, void (*emit)(void *, const char *)) {
  @autoreleasepool {
    NSString *name = [NSString stringWithUTF8String:path];
    if (name) emit(context, mx_asset_path(name).fileSystemRepresentation);
  }
}

void mx_decode_image(const char *path, MxAssetPixels emit, void *context) {
  @autoreleasepool {
    NSString *name = [NSString stringWithUTF8String:path];
    CGContextRef bitmap = name ? mx_read_bitmap(name) : NULL;
    if (!bitmap) return;
    emit(context, CGBitmapContextGetData(bitmap), (uint32_t)CGBitmapContextGetWidth(bitmap),
      (uint32_t)CGBitmapContextGetHeight(bitmap), CGBitmapContextGetBytesPerRow(bitmap),
      MX_ASSET_PREMULTIPLIED_RGBA);
    CGContextRelease(bitmap);
  }
}

@implementation MxRenderer {
  id<MTLCommandQueue> _queue;
  id<MTLRenderPipelineState> _pipeline;
  id<MTLTexture> _blank;
  id<MTLBuffer> _emptyEdges;
  NSMutableData *_instances;
  NSMutableData *_batches;
  NSMutableData *_edges;
  MxLayers *_layers;
  NSMutableData *_layerItems;
  NSUInteger _layerDepth;
  size_t _pathBudget;
  NSMutableArray<id<MTLTexture>> *_images;
  NSMutableArray<MxVideoTextures *> *_videos;
  NSMutableDictionary<NSNumber *, id<MTLTexture>> *_glyphPages;
  CVMetalTextureCacheRef _videoCache;
  MxTextureCache *_imageCache;
  MxSurfaceCache *_surfaces;
  NSArray<MxBuffers *> *_buffers;
  NSUInteger _nextBuffers;
  dispatch_semaphore_t _available;
}

- (instancetype)initWithDevice:(id<MTLDevice>)device format:(MTLPixelFormat)format {
  self = [super init];
  if (!self) return nil;
  _device = device;
  _queue = [device newCommandQueue];
  NSError *error = nil;
  id<MTLLibrary> library = [device newLibraryWithSource:@(mx_shader) options:nil error:&error];
  if (!library) {
    NSLog(@"Moxy UI Metal shader: %@", error);
    return nil;
  }
  MTLRenderPipelineDescriptor *desc = [MTLRenderPipelineDescriptor new];
  desc.vertexFunction = [library newFunctionWithName:@"mx_vertex"];
  desc.fragmentFunction = [library newFunctionWithName:@"mx_fragment"];
  MTLRenderPipelineColorAttachmentDescriptor *color = desc.colorAttachments[0];
  color.pixelFormat = format;
  color.blendingEnabled = YES;
  color.sourceRGBBlendFactor = MTLBlendFactorOne;
  color.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
  color.sourceAlphaBlendFactor = MTLBlendFactorOne;
  color.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
  _pipeline = [device newRenderPipelineStateWithDescriptor:desc error:&error];
  if (!_queue || !_pipeline) {
    NSLog(@"Moxy UI Metal pipeline: %@", error);
    return nil;
  }
  MTLTextureDescriptor *blank = [MTLTextureDescriptor
    texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm width:1 height:1 mipmapped:NO];
  blank.storageMode = MTLStorageModeShared;
  _blank = [device newTextureWithDescriptor:blank];
  uint8_t zero = 0;
  [_blank replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:&zero bytesPerRow:1];
  _instances = [NSMutableData new];
  _layers = mx_layers_new();
  if (!_layers) return nil;
  _layerItems = [NSMutableData new];
  _batches = [NSMutableData new];
  _edges = [NSMutableData new];
  _pathBudget = mx_path_tile_budget();
  _emptyEdges = [device newBufferWithLength:sizeof(vector_float4) options:MTLResourceStorageModeShared];
  _images = [NSMutableArray new];
  _videos = [NSMutableArray new];
  _surfaces = mx_surface_cache_new(MX_SURFACE_IMMUTABLE, mx_release_texture_reference);
  _imageCache = mx_texture_cache_new(mx_release_texture_reference);
  _spriteCache = mx_texture_cache_new(mx_release_texture_reference);
  if (!_surfaces || !_imageCache || !_spriteCache) return nil;
  _buffers = @[[MxBuffers new], [MxBuffers new], [MxBuffers new]];
  _available = dispatch_semaphore_create(buffered_frames);
  _glyphs = [NSMutableDictionary new];
  _glyphPages = [NSMutableDictionary new];
  _glyphAtlas = mx_glyph_atlas_new(false);
  if (!_glyphAtlas) return nil;
  return self;
}

- (void)dealloc {
  mx_surface_cache_free(_surfaces);
  mx_layers_free(_layers);
  mx_glyph_atlas_free(_glyphAtlas);
  mx_texture_cache_free(_imageCache);
  mx_texture_cache_free(_spriteCache);
  if (_videoCache) CFRelease(_videoCache);
}

- (void)resetAtlas {
  [_glyphs removeAllObjects];
  [_glyphPages removeAllObjects];
  mx_glyph_atlas_reset(_glyphAtlas);
}

- (id<MTLTexture>)glyphPage:(uint32_t)index {
  NSNumber *key = @(index);
  id<MTLTexture> texture = _glyphPages[key];
  if (texture) return texture;
  MxGlyphPage page;
  if (!mx_glyph_atlas_page(_glyphAtlas, index, &page)) return nil;
  const NSUInteger side = MX_GLYPH_ATLAS_SIDE;
  MTLPixelFormat format = page.channels == 4 ? MTLPixelFormatRGBA8Unorm : MTLPixelFormatR8Unorm;
  MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
    width:side height:side mipmapped:NO];
  desc.storageMode = MTLStorageModeShared;
  texture = [_device newTextureWithDescriptor:desc];
  if (!texture) return nil;
  void *empty = calloc(side * side, page.channels);
  if (!empty) return nil;
  [texture replaceRegion:MTLRegionMake2D(0, 0, side, side) mipmapLevel:0
               withBytes:empty bytesPerRow:side * page.channels];
  free(empty);
  _glyphPages[key] = texture;
  return texture;
}

- (void)appendOrdered:(MxInstance)item page:(NSUInteger)page {
  NSUInteger index = _instances.length / sizeof(item);
  NSUInteger count = _batches.length / sizeof(MxBatch);
  MxBatch *batches = _batches.mutableBytes;
  MxBatch *last = count ? &batches[count - 1] : NULL;
  uint64_t prior = !last || last->page == NSNotFound ? 0 : (uint64_t)last->page + 1;
  uint64_t incoming = page == NSNotFound ? 0 : (uint64_t)page + 1;
  if (last && mx_scene_can_batch(prior, incoming, false, false)) {
    if (incoming) last->page = page;
    last->count++;
  } else {
    MxBatch batch = {index, 1, page};
    [_batches appendBytes:&batch length:sizeof(batch)];
  }
  [_instances appendBytes:&item length:sizeof(item)];
}

- (void)append:(MxInstance)item page:(NSUInteger)page {
  if (_layerDepth == 0) {
    [self appendOrdered:item page:page];
    return;
  }
  uint64_t texture = page == NSNotFound ? 0 : (uint64_t)page + 1;
  mx_layers_record(_layers, (const float *)&item.rect, (const float *)&item.clip,
    (const float *)&item.params, texture);
  MxLayerItem pending = {item, page};
  [_layerItems appendBytes:&pending length:sizeof(pending)];
}

- (void)beginLayer {
  mx_layers_begin(_layers);
  _layerDepth++;
}

- (void)endLayer {
  if (_layerDepth == 0) return;
  const size_t *order = NULL;
  size_t count = mx_layers_end(_layers, &order);
  if (--_layerDepth > 0) return;
  const MxLayerItem *items = _layerItems.bytes;
  for (size_t i = 0; i < count; i++) {
    MxLayerItem pending = items[order[i]];
    [self appendOrdered:pending.item page:pending.page];
  }
  _layerItems.length = 0;
}

- (NSUInteger)edgeCount { return _edges.length / sizeof(vector_float4); }

- (NSUInteger)appendEdge:(vector_float4)edge {
  NSUInteger start = self.edgeCount;
  [_edges appendBytes:&edge length:sizeof(edge)];
  return start;
}

- (void)appendPath:(MxInstance)item start:(NSUInteger)start scale:(float)scale {
  const vector_float4 *edges = _edges.bytes;
  size_t count = self.edgeCount - start;
  MxPathDraw draw = {self, item, start};
  if (!mx_path_tile(edges + start, count, &item.rect, &item.clip, item.params.y, scale,
        item.links.z, &_pathBudget, &draw, mx_append_tiles)) {
    [self append:item page:NSNotFound];
  }
}

- (void)replacePath:(MxPathDraw *)draw tiles:(const MxPathTile *)tiles count:(size_t)count
    edges:(const void *)edges edgeCount:(size_t)edgeCount {
  NSUInteger offset = draw->start * sizeof(vector_float4);
  [_edges replaceBytesInRange:NSMakeRange(offset, _edges.length - offset)
    withBytes:edges length:edgeCount * sizeof(vector_float4)];
  MxInstance item = draw->item;
  item.params.x = 1;
  for (size_t i = 0; i < count; i++) {
    const MxPathTile *tile = tiles + i;
    // the tile bounds already include the original clip
    item.clip = (vector_float4){tile->bounds[0], tile->bounds[1], tile->bounds[2], tile->bounds[3]};
    item.links = (vector_uint4){(uint32_t)draw->start + tile->start, tile->count,
      item.links.z, (uint32_t)tile->winding};
    [self append:item page:NSNotFound];
  }
}

- (void)appendImage:(MxInstance)item texture:(id<MTLTexture>)texture {
  NSUInteger index = [_images indexOfObjectIdenticalTo:texture];
  if (index == NSNotFound) {
    index = _images.count;
    [_images addObject:texture];
  }
  [self append:item page:image_page + index];
}

- (CVMetalTextureCacheRef)videoCache {
  if (!_videoCache)
    CVMetalTextureCacheCreate(kCFAllocatorDefault, NULL, _device, NULL, &_videoCache);
  return _videoCache;
}

- (void)appendVideo:(MxInstance)item textures:(MxVideoTextures *)textures {
  NSUInteger index = _videos.count;
  [_videos addObject:textures];
  [self append:item page:video_page + index];
}

- (id<MTLTexture>)surfaceTexture:(uint64_t)source revision:(uint64_t)revision
  pixels:(const uint8_t *)pixels width:(NSUInteger)width height:(NSUInteger)height stride:(NSUInteger)stride {
  const void *cached = mx_surface_cache_select(_surfaces, source, revision, width, height, NULL);
  if (cached) return (__bridge id<MTLTexture>)cached;
  id<MTLTexture> texture = mx_rgba_texture(_device, width, height, pixels, stride);
  if (!texture) return nil;
  const void *reference = (__bridge_retained const void *)texture;
  if (!mx_surface_cache_store(_surfaces, source, revision, width, height, reference))
    mx_release_texture_reference(reference);
  return texture;
}

- (id<MTLTexture>)imageAtPath:(NSString *)path {
  const char *name = path.UTF8String;
  if (!name) return nil;
  MxTextureKey key = { .kind = MX_TEXTURE_IMAGE, .name = name, .length = strlen(name) };
  id<MTLTexture> texture = mx_cached_texture(_imageCache, &key);
  if (texture) return texture;
  CGContextRef bitmap = mx_read_bitmap(path);
  if (!bitmap) return nil;
  size_t width = CGBitmapContextGetWidth(bitmap);
  size_t height = CGBitmapContextGetHeight(bitmap);
  texture = mx_rgba_texture(_device, width, height, CGBitmapContextGetData(bitmap),
    CGBitmapContextGetBytesPerRow(bitmap));
  CGContextRelease(bitmap);
  mx_store_texture(_imageCache, &key, texture, (uint64_t)width * height * 4, SIZE_MAX);
  return texture;
}

- (id<MTLTexture>)imageAtPath:(NSString *)path time:(double)time delay:(double *)delay {
  const char *name = path.UTF8String;
  if (!name) return nil;
  MxTextureKey file = { .kind = MX_TEXTURE_IMAGE, .name = name, .length = strlen(name) };
  id<MTLTexture> texture = mx_cached_texture(_imageCache, &file);
  if (texture) return texture;
  const MxAnimation *animation = mx_animation_open(path.fileSystemRepresentation);
  if (!animation) return [self imageAtPath:path];
  MxAnimationFrame decoded;
  if (mx_animation_frame(animation, time, &decoded)) {
    MxTextureKey key = { .kind = MX_TEXTURE_ANIMATION, .source = decoded.id, .mode = decoded.index };
    texture = mx_cached_texture(_spriteCache, &key);
    if (!texture) {
      NSUInteger stride = (NSUInteger)decoded.width * 4;
      texture = mx_rgba_texture(_device, decoded.width, decoded.height, decoded.pixels, stride);
      mx_store_sprite(_spriteCache, &key, texture, (uint64_t)stride * decoded.height);
    }
    if (texture && delay) *delay = decoded.delay;
  }
  mx_animation_close(animation);
  return texture ?: [self imageAtPath:path];
}

- (void)beginFrame {
  if (mx_glyph_atlas_needs_reset(_glyphAtlas, _glyphs.count)) [self resetAtlas];
  if (_layerDepth > 0) {
    mx_layers_reset(_layers);
    _layerDepth = 0;
    _layerItems.length = 0;
  }
  _instances.length = 0;
  _batches.length = 0;
  _edges.length = 0;
  _pathBudget = mx_path_tile_budget();
  [_images removeAllObjects];
  [_videos removeAllObjects];
}

- (id<MTLCommandBuffer>)encode:(MTLRenderPassDescriptor *)pass viewport:(CGSize)logical {
  dispatch_semaphore_wait(_available, DISPATCH_TIME_FOREVER);
  MxBuffers *buffers = _buffers[_nextBuffers];
  if (_instances.length) {
    buffers.instances = mx_upload(_device, buffers.instances, _instances);
    if (_edges.length) buffers.edges = mx_upload(_device, buffers.edges, _edges);
    if (!buffers.instances || (_edges.length && !buffers.edges)) {
      dispatch_semaphore_signal(_available);
      return nil;
    }
  }
  id<MTLCommandBuffer> command = [_queue commandBuffer];
  id<MTLRenderCommandEncoder> encoder = [command renderCommandEncoderWithDescriptor:pass];
  if (!encoder) {
    dispatch_semaphore_signal(_available);
    return nil;
  }
  if (_instances.length) {
    vector_float2 viewport = {(float)logical.width, (float)logical.height};
    [encoder setRenderPipelineState:_pipeline];
    [encoder setVertexBuffer:buffers.instances offset:0 atIndex:0];
    [encoder setVertexBytes:&viewport length:sizeof(viewport) atIndex:1];
    [encoder setFragmentBuffer:buffers.instances offset:0 atIndex:0];
    id<MTLBuffer> edges = _edges.length ? buffers.edges : _emptyEdges;
    [encoder setFragmentBuffer:edges offset:0 atIndex:1];
    uint32_t displayP3 = self.displayP3;
    [encoder setFragmentBytes:&displayP3 length:sizeof(displayP3) atIndex:2];
    const MxBatch *batches = _batches.bytes;
    for (NSUInteger i = 0; i < _batches.length / sizeof(MxBatch); i++) {
      MxBatch batch = batches[i];
      id<MTLTexture> texture;
      id<MTLTexture> chroma = _blank;
      if (batch.page == NSNotFound) {
        texture = _blank;
      } else if (batch.page >= video_page) {
        MxVideoTextures *planes = _videos[batch.page - video_page];
        texture = planes.image;
        chroma = planes.chroma ?: _blank;
      } else if (batch.page >= image_page) {
        texture = _images[batch.page - image_page];
      } else {
        texture = _glyphPages[@((uint32_t)batch.page)] ?: _blank;
      }
      [encoder setFragmentTexture:texture atIndex:0];
      [encoder setFragmentTexture:chroma atIndex:1];
      [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6
                instanceCount:batch.count baseInstance:batch.start];
    }
  }
  [encoder endEncoding];
  dispatch_semaphore_t available = _available;
  NSArray *videoTextures = _videos.count ? [_videos copy] : nil;
  [command addCompletedHandler:^(id<MTLCommandBuffer> finished) {
    // Core Video requires its texture wrappers to outlive every sampling command.
    (void)videoTextures.count;
    dispatch_semaphore_signal(available);
    if (finished.error) NSLog(@"Moxy UI Metal frame: %@", finished.error);
  }];
  _nextBuffers = (_nextBuffers + 1) % buffered_frames;
  return command;
}

- (BOOL)drawLayer:(CAMetalLayer *)layer viewport:(CGSize)logical scale:(float)scale
           token:(int)token callback:(MxFrame)draw {
  @autoreleasepool {
    id<CAMetalDrawable> drawable = [layer nextDrawable];
    if (!drawable) return NO;
    BOOL opaque = layer.opaque;
    [self beginFrame];
    MxRenderFrame frame = {self, scale};
    draw(token, &frame, logical.width, logical.height, mxp_now());

    MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
    MTLRenderPassColorAttachmentDescriptor *color = pass.colorAttachments[0];
    color.texture = drawable.texture;
    color.loadAction = MTLLoadActionClear;
    color.storeAction = MTLStoreActionStore;
    color.clearColor = MTLClearColorMake(0, 0, 0, opaque ? 1 : 0);
    id<MTLCommandBuffer> command = [self encode:pass viewport:logical];
    if (!command) return NO;
    [command presentDrawable:drawable];
    [command commit];
    return YES;
  }
}
@end

static void mx_append_tiles(void *context, const MxPathTile *tiles, size_t count,
    const void *edges, size_t edge_count) {
  MxPathDraw *draw = context;
  [draw->renderer replacePath:draw tiles:tiles count:count edges:edges edgeCount:edge_count];
}

vector_float4 mx_color(uint32_t rgba, float opacity) {
  return (vector_float4){
    ((rgba >> 24) & 255) / 255.0f, ((rgba >> 16) & 255) / 255.0f,
    ((rgba >> 8) & 255) / 255.0f, (rgba & 255) / 255.0f * opacity
  };
}

void mxp_layer_begin(void *raw) {
  MxRenderFrame *frame = raw;
  if (frame) [frame->renderer beginLayer];
}

void mxp_layer_end(void *raw) {
  MxRenderFrame *frame = raw;
  if (frame) [frame->renderer endLayer];
}

void mxp_quad(void *raw, float x, float y, float w, float h,
              float cx, float cy, float cw, float ch, uint32_t top, uint32_t bottom,
              float radius, float border, uint32_t stroke, float opacity, int axis) {
  MxInstance item;
  if (!raw || !mx_scene_quad(&item, x, y, w, h, cx, cy, cw, ch, top, bottom,
      radius, border, stroke, opacity, axis)) return;
  MxRenderFrame *frame = raw;
  [frame->renderer append:item page:NSNotFound];
}

static vector_float4 shape_vector(const float v[4]) {
  return (vector_float4){v[0], v[1], v[2], v[3]};
}

static MxInstance shape_instance(const MxShapePaint *shape) {
  MxInstance item;
  mx_scene_shape(&item, shape);
  return item;
}

void mxp_fill_quad(void *raw, const MxShapePaint *shape) {
  if (!raw || !shape || shape->rect[2] <= 0 || shape->rect[3] <= 0 ||
      shape->clip[2] <= 0 || shape->clip[3] <= 0) return;
  MxRenderFrame *frame = raw;
  [frame->renderer append:shape_instance(shape) page:NSNotFound];
}

void mxp_outline_quad(void *raw, const MxShapePaint *shape, const MxQuadOutline *outline) {
  if (!raw || !shape || !outline || shape->rect[2] <= 0 || shape->rect[3] <= 0 ||
      shape->clip[2] <= 0 || shape->clip[3] <= 0) return;
  MxRenderFrame *frame = raw;
  MxInstance item = shape_instance(shape);
  vector_float4 radii = shape_vector(outline->radii);
  if (item.first.w <= 0 && item.second.w <= 0 && item.stroke.w <= 0) return;
  // the frame's vector buffer also holds the two vectors for a styled quad
  NSUInteger start = [frame->renderer appendEdge:radii];
  [frame->renderer appendEdge:shape_vector(outline->widths)];
  item.params.w = 8;
  item.links = (vector_uint4){(uint32_t)start, outline->dashed != 0, 0, 0};
  [frame->renderer append:item page:NSNotFound];
}

void mxp_box_shadow(void *raw, const MxBoxShadow *shadow) {
  if (!raw || !shadow || shadow->area[2] <= 0 || shadow->area[3] <= 0 || shadow->color[3] <= 0) return;
  MxRenderFrame *frame = raw;
  uint32_t mask = 0, blur = 0;
  if (shadow->mode == 1) mask = (uint32_t)[frame->renderer appendEdge:shape_vector(shadow->mask)];
  if (shadow->mode != 2 && shadow->blur > 0 && shadow->shape[2] > 0 && shadow->shape[3] > 0) {
    blur = (uint32_t)[frame->renderer appendEdge:shape_vector(shadow->blur_geometry)];
    [frame->renderer appendEdge:shape_vector(shadow->blur_radii)];
    [frame->renderer appendEdge:shape_vector(shadow->blur_powers)];
    [frame->renderer appendEdge:shape_vector(shadow->blur_weights)];
  }
  MxInstance item = {
    .rect = shape_vector(shadow->area), .clip = shape_vector(shadow->area),
    .first = shape_vector(shadow->color), .second = shape_vector(shadow->shape),
    .stroke = shape_vector(shadow->mask_radii), .uv = shape_vector(shadow->shape_radii),
    .params = {0, shadow->blur, shadow->mode, 11}, .links = {mask, blur, 0, 0},
  };
  [frame->renderer append:item page:NSNotFound];
}

static void append_decoration(void *context, const void *instance) {
  MxRenderFrame *frame = context;
  MxInstance item;
  memcpy(&item, instance, sizeof(item));
  [frame->renderer append:item page:NSNotFound];
}

void mxp_text_decoration(void *raw, float x, float y, float width,
  float cx, float cy, float cw, float ch, uint32_t color, float thickness, float opacity, int wavy) {
  mxp_text_decoration_excluding(raw, x, y, width, cx, cy, cw, ch, color, thickness, opacity,
    wavy, NULL, 0);
}

void mxp_text_decoration_excluding(void *raw, float x, float y, float width,
  float cx, float cy, float cw, float ch, uint32_t color, float thickness, float opacity, int wavy,
  const MxUnderlineExclusion *exclusions, size_t count) {
  MxRenderFrame *frame = raw;
  if (!frame) return;
  mx_scene_text_decoration(frame->scale, x, y, width, cx, cy, cw, ch, color, thickness,
    opacity, wavy, exclusions, count, frame, append_decoration);
}

unsigned int mxp_path_begin(void *raw) {
  MxRenderFrame *frame = raw;
  return frame ? (unsigned int)[frame->renderer edgeCount] : 0;
}

void mxp_path_edge(void *raw, float x, float y, float next_x, float next_y) {
  MxRenderFrame *frame = raw;
  if (frame) [frame->renderer appendEdge:(vector_float4){x, y, next_x, next_y}];
}

static void append_path(MxRenderFrame *frame, unsigned int start, MxInstance item, int rule) {
  if (item.clip.z <= 0 || item.clip.w <= 0 || frame->renderer.edgeCount <= start) return;
  NSUInteger count = frame->renderer.edgeCount - start;
  float half_stroke = item.params.y / 2;
  float margin = half_stroke + 1;
  item.rect += (vector_float4){-margin, -margin, 2 * margin, 2 * margin};
  item.params = (vector_float4){0, half_stroke, item.params.z, 3};
  item.links = (vector_uint4){start, (unsigned int)count, rule, 0};
  [frame->renderer appendPath:item start:start scale:frame->scale];
}

void mxp_path_end(void *raw, unsigned int start, float x, float y, float width, float height,
                  float cx, float cy, float cw, float ch, uint32_t first, uint32_t second,
                  uint32_t stroke, float stroke_width, float opacity, int axis, int rule) {
  if (!raw || opacity <= 0) return;
  MxInstance item = {
    .rect = {x, y, width, height},
    .clip = {cx, cy, cw, ch}, .first = mx_color(first, opacity), .second = mx_color(second, opacity),
    .stroke = mx_color(stroke, opacity), .params = {0, stroke_width, axis, 3},
  };
  append_path(raw, start, item, rule);
}

void mxp_fill_path(void *raw, unsigned int start, const MxShapePaint *shape, int rule) {
  if (raw && shape) append_path(raw, start, shape_instance(shape), rule);
}

NSString *mx_asset_path(NSString *name) {
  if (!name.isAbsolutePath) {
    NSString *relative = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:name];
    if (relative && [NSFileManager.defaultManager fileExistsAtPath:relative]) return relative;
    NSString *directory = NSFileManager.defaultManager.currentDirectoryPath;
    return [directory stringByAppendingPathComponent:name];
  }
  return name;
}

int mxp_image(void *raw, const char *path, const MxSurfacePaint *style,
               double time, double *delay) {
  if (delay) *delay = 0;
  if (!raw || !path || !mx_scene_image_visible(style)) return 0;
  MxRenderFrame *frame = raw;
  NSString *name = [NSString stringWithUTF8String:path];
  if (!name) return 0;
  id<MTLTexture> image = [frame->renderer imageAtPath:mx_asset_path(name) time:time delay:delay];
  if (!image) return 0;
  [frame->renderer appendImage:mx_image_instance(style, image.width, image.height) texture:image];
  return 1;
}

MxInstance mx_image_instance(const MxSurfacePaint *style, NSUInteger width, NSUInteger height) {
  MxInstance item;
  mx_scene_image(&item, style, (uint32_t)width, (uint32_t)height);
  return item;
}

int mxp_image_cached(void *raw, const char *path, const MxSurfacePaint *style,
  double time, double *delay) {
  if (delay) *delay = 0;
  if (!raw || !path || !mx_scene_image_visible(style)) return MX_IMAGE_FAILED;
  int state;
  const MxAsset *asset = mx_asset_request(path, &state);
  if (!asset) return state;
  MxRenderFrame *frame = raw;
  MxAnimationFrame decoded;
  id<MTLTexture> texture = nil;
  if (mx_asset_frame(asset, time, &decoded)) {
    texture = mx_asset_texture(frame->renderer, decoded);
    if (texture && delay) *delay = decoded.delay;
  }
  mx_asset_close(asset);
  if (!texture) return MX_IMAGE_FAILED;
  [frame->renderer appendImage:mx_image_instance(style, texture.width, texture.height) texture:texture];
  return MX_IMAGE_READY;
}

id<MTLTexture> mx_asset_texture(MxRenderer *renderer, MxAnimationFrame decoded) {
  MxTextureKey key = { .kind = MX_TEXTURE_ASSET, .source = decoded.id, .mode = decoded.index };
  id<MTLTexture> texture = mx_cached_texture(renderer.spriteCache, &key);
  if (texture) return texture;
  NSUInteger stride = (NSUInteger)decoded.width * 4;
  texture = mx_rgba_texture(renderer.device, decoded.width, decoded.height, decoded.pixels, stride);
  mx_store_sprite(renderer.spriteCache, &key, texture, (uint64_t)stride * decoded.height);
  return texture;
}
