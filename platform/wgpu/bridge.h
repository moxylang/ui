#ifndef MOXY_UI_WGPU_BRIDGE_H
#define MOXY_UI_WGPU_BRIDGE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct MxGpu MxGpu;
typedef struct MxGpuTarget MxGpuTarget;
typedef struct MxGpuFrame MxGpuFrame;
typedef struct MxGpuScene MxGpuScene;
typedef struct MxGpuTexture MxGpuTexture;
typedef struct MxRenderer MxRenderer;
typedef struct { MxRenderer *renderer; float scale; bool lcd; } MxRenderFrame;

MxRenderer *mx_renderer_new(MxGpu *gpu, MxGpuTarget *target);
void mx_renderer_free(MxRenderer *renderer);
void mx_begin_frame(MxRenderer *renderer);
bool mx_render(MxRenderer *renderer, MxGpuFrame *target, float width, float height, float alpha);
bool mx_renderer_lcd_supported(const MxRenderer *renderer);
typedef struct { uint32_t start, count, lcd; MxGpuTexture *texture; } MxGpuBatch;

MxGpu *mxg_new(void);
void mxg_free(MxGpu *gpu);
const char *mxg_backend(MxGpu *gpu);
MxGpuTarget *mxg_surface(MxGpu *gpu, void *display, void *wayland_surface,
                         unsigned long x11_window, int screen, unsigned long alpha_visual);
bool mxg_transparency_supported(const MxGpuTarget *target);
bool mxg_set_transparency(MxGpuTarget *target, bool transparent);
#ifdef _WIN32
MxGpuTarget *mxg_hwnd(MxGpu *gpu, void *hwnd, void *instance);
bool mxg_composition_available(const MxGpu *gpu);
MxGpuTarget *mxg_composition(const MxGpu *gpu, void *hwnd, uint32_t width, uint32_t height);
#endif
MxGpuTarget *mxg_offscreen(MxGpu *gpu, uint32_t width, uint32_t height);
void mxg_target_free(MxGpuTarget *target);
MxGpuFrame *mxg_acquire(MxGpu *gpu, MxGpuTarget *target, uint32_t width, uint32_t height);
void mxg_frame_free(MxGpuFrame *frame);
MxGpuScene *mxg_scene_new(MxGpu *gpu, MxGpuTarget *target);
void mxg_scene_free(MxGpuScene *scene);
MxGpuTexture *mxg_texture(MxGpu *gpu, uint32_t width, uint32_t height, uint32_t channels);
void mxg_texture_free(MxGpuTexture *texture);
void mxg_texture_write(MxGpu *gpu, MxGpuTexture *texture, const uint8_t *pixels);
bool mxg_draw(MxGpu *gpu, MxGpuFrame *frame, MxGpuScene *scene, float logical_w, float logical_h,
              float alpha, const void *items, uint32_t item_count, const void *edges,
              uint32_t edge_count, const MxGpuBatch *batches, uint32_t batch_count);
bool mxg_readback(MxGpu *gpu, MxGpuTarget *target, uint8_t *output);

#endif
