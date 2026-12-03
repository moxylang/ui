#ifndef MOXY_UI_GPU_SCENE_H
#define MOXY_UI_GPU_SCENE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct MxLayers MxLayers;
MxLayers *mx_layers_new(void);
void mx_layers_free(MxLayers *layers);
void mx_layers_reset(MxLayers *layers);
bool mx_layers_active(const MxLayers *layers);
void mx_layers_begin(MxLayers *layers);
void mx_layers_record(MxLayers *layers, const float rect[4], const float clip[4],
  const float params[4], uint64_t texture);
size_t mx_layers_end(MxLayers *layers, const size_t **indices);
bool mx_scene_can_batch(uint64_t prior, uint64_t incoming, bool prior_lcd, bool incoming_lcd);
bool mx_scene_rgb_mask(const uint8_t *coverage, size_t length);
bool mx_scene_quad(void *instance, float x, float y, float w, float h,
  float cx, float cy, float cw, float ch, uint32_t first, uint32_t second,
  float radius, float border, uint32_t stroke, float opacity, int mode);
void mx_scene_shape(void *instance, const void *shape);
bool mx_scene_image_visible(const void *style);
void mx_scene_image(void *instance, const void *style, uint32_t width, uint32_t height);
void mx_scene_svg(void *instance, const void *style, bool tinted, uint32_t tint, const float *transform);
bool mx_svg_visible(const float *rect, const float *clip, const float *transform);
void mx_svg_size(float width, float height, float scale, const float *transform, uint32_t *dimensions);
void mx_svg_viewport(int fit, float width, float height, float *viewport);
void mx_svg_raster_fit(uint32_t width, uint32_t height, int fit, const float *viewport,
  float source_width, float source_height, float *placement);
typedef struct MxTextureCache MxTextureCache;
enum { MX_TEXTURE_IMAGE, MX_TEXTURE_ASSET, MX_TEXTURE_ANIMATION, MX_TEXTURE_VECTOR };
typedef struct {
  const char *name;
  size_t length;
  uint64_t source;
  uint32_t kind, width, height, mode, viewport[2];
} MxTextureKey;
MxTextureCache *mx_texture_cache_new(void (*release)(const void *));
void mx_texture_cache_clear(MxTextureCache *cache);
void mx_texture_cache_free(MxTextureCache *cache);
const void *mx_texture_cache_get(MxTextureCache *cache, const MxTextureKey *key);
/* A successful insert takes the caller's reference. get and visit borrow stored references. */
bool mx_texture_cache_insert(MxTextureCache *cache, const MxTextureKey *key,
  const void *value, uint64_t cost);
size_t mx_texture_cache_count(const MxTextureCache *cache);
void mx_texture_cache_trim(MxTextureCache *cache, size_t count_limit, uint64_t byte_limit);
void mx_texture_cache_visit(const MxTextureCache *cache, void *context, void (*emit)(void *, const void *));
typedef struct MxSurfaceCache MxSurfaceCache;
enum { MX_SURFACE_IMMUTABLE, MX_SURFACE_FIXED_SIZE, MX_SURFACE_RESIZABLE };
size_t mx_surface_rgba_size(int width, int height, int stride, size_t length);
MxSurfaceCache *mx_surface_cache_new(int policy, void (*release)(const void *));
void mx_surface_cache_free(MxSurfaceCache *cache);
void mx_surface_cache_begin(MxSurfaceCache *cache);
/* A selected texture is borrowed. An in-place update must be committed with a null texture. */
const void *mx_surface_cache_select(MxSurfaceCache *cache, uint64_t source, uint64_t revision,
  uint32_t width, uint32_t height, bool *update);
/* A successful store of a non-null texture takes the caller's reference. */
bool mx_surface_cache_store(MxSurfaceCache *cache, uint64_t source, uint64_t revision,
  uint32_t width, uint32_t height, const void *texture);
void mx_surface_cache_visit(const MxSurfaceCache *cache, void *context,
  void (*emit)(void *, const void *, uint32_t));
void mx_scene_text_decoration(float scale, float x, float y, float width, float cx, float cy,
  float cw, float ch, uint32_t rgba, float thickness, float opacity, int wavy,
  const void *exclusions, size_t count, void *context, void (*emit)(void *, const void *));

enum { MX_GLYPH_ATLAS_SIDE = 1024 };
enum { MX_GLYPH_MASK = 1, MX_GLYPH_COLOR = 5, MX_GLYPH_LCD = 12 };
typedef struct MxGlyphAtlas MxGlyphAtlas;
typedef struct {
  const uint8_t *pixels;
  size_t length, stride;
  int32_t left, top;
  uint32_t width, height, kind;
  bool padded; /* the bitmap already includes its sampling border */
} MxGlyphRaster;
typedef struct {
  int32_t left, top;
  uint32_t x, y, width, height, page, kind;
} MxGlyphPlacement;
typedef struct {
  const uint8_t *pixels;
  uint32_t channels, revision;
} MxGlyphPage;
MxGlyphAtlas *mx_glyph_atlas_new(bool keep_pixels);
void mx_glyph_atlas_reset(MxGlyphAtlas *atlas);
void mx_glyph_atlas_free(MxGlyphAtlas *atlas);
bool mx_glyph_atlas_needs_reset(const MxGlyphAtlas *atlas, size_t glyphs);
bool mx_glyph_atlas_page(const MxGlyphAtlas *atlas, uint32_t index, MxGlyphPage *output);
bool mx_glyph_atlas_insert(MxGlyphAtlas *atlas, const MxGlyphRaster *raster, MxGlyphPlacement *output);
void mx_glyph_premultiply(uint8_t *rgba, size_t length);
uint32_t mx_glyph_subpixel_x(double *pixels);
bool mx_scene_glyph(void *output, const MxGlyphPlacement *glyph, double x, double y, float scale,
  bool snap_x, bool snap_y, const void *clip, uint32_t rgba, float opacity);

#endif
