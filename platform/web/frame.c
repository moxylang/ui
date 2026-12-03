#include <stddef.h>
#include <stdlib.h>
#include "frame.h"
#include "../platform.h"

extern void *mxw_scene_new(void);
extern void mxw_scene_free(void *scene);
extern void mxw_scene_begin(void *scene, float scale, int lcd_supported);
extern void mxw_scene_data(void *scene, SceneData *data);
extern int mxp_font_data(const void *bytes, long length);
extern void mxw_svg_font_data(const void *bytes, size_t length);
extern int mxw_asset_arrived(unsigned id, const void *bytes, size_t length);

__attribute__((import_module("moxy_web"), import_name("asset_request")))
extern void request_asset(unsigned id, const char *path);

void mxw_request_asset(unsigned id, const char *path) { request_asset(id, path); }

static void *scene;
static SceneData data;
static int lcd_supported;

__attribute__((export_name("subpixel_available")))
void subpixel_available(int support) { lcd_supported = support != 0; }

int mxw_subpixel_available(void) { return lcd_supported; }

__attribute__((export_name("allocate")))
void *allocate(size_t length) { return malloc(length); }

__attribute__((export_name("release")))
void release(void *bytes) { free(bytes); }

__attribute__((export_name("register_font")))
int register_font(const void *bytes, long length) {
  int result = mxp_font_data(bytes, length);
  if (result == 2) mxw_svg_font_data(bytes, (size_t)length);
  return result;
}

__attribute__((export_name("asset_ready")))
int asset_ready(unsigned id, const void *bytes, size_t length) { return mxw_asset_arrived(id, bytes, length); }

void *mxw_frame_begin(float scale) {
  if (!scene) scene = mxw_scene_new();
  if (scene) mxw_scene_begin(scene, scale, lcd_supported);
  return scene;
}

const SceneData *mxw_frame_finish(void) {
  if (!scene) return NULL;
  mxw_scene_data(scene, &data);
  return &data;
}

void mxw_frame_destroy(void) {
  mxw_scene_free(scene);
  scene = NULL;
}

#ifndef MX_WEB_APP
extern void mxw_paint_frame(void *scene, float width, float height, double time, float level);

// A standalone scene is painted explicitly by the browser fixture.
void mxp_redraw(int token) { (void)token; }
void mxp_schedule_frame(int token) { (void)token; }
int mxp_image_clipboard(int token, int request, const uint8_t *png, size_t length,
                        MxClipboardResult complete) {
  (void)token; (void)request; (void)png; (void)length; (void)complete;
  return 0;
}
void mxp_cancel_image_clipboard(int request) { (void)request; }

__attribute__((export_name("paint")))
const SceneData *paint(float width, float height, float scale, double time, float level) {
  void *canvas = mxw_frame_begin(scale);
  if (!canvas) return NULL;
  mxw_paint_frame(canvas, width, height, time, level);
  return mxw_frame_finish();
}

__attribute__((export_name("destroy")))
void destroy(void) { mxw_frame_destroy(); }
#endif
