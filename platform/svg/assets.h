#ifndef MOXY_UI_ASSETS_H
#define MOXY_UI_ASSETS_H
#include <stddef.h>

#include "animation.h"

typedef struct MxAsset MxAsset;
enum { MX_IMAGE_MISSING, MX_IMAGE_LOADING, MX_IMAGE_READY, MX_IMAGE_FAILED, MX_IMAGE_RESIZING };
typedef void (*MxAssetPixels)(void *, const uint8_t *, uint32_t, uint32_t, size_t, uint32_t);
enum { MX_ASSET_PREMULTIPLIED_RGBA = 0x104 };

const MxAsset *mx_asset_request(const char *path, int *state);
const MxAsset *mx_asset_request_svg(const char *source, int inline_data, uint32_t width,
  uint32_t height, int fit, float logical_width, float logical_height, int *state, uint64_t *ticket);
int mx_asset_ticket_status(uint64_t ticket);
int mx_asset_status(const char *path);
void mx_asset_forget(const char *path);
void mx_asset_close(const MxAsset *asset);
int mx_asset_frame(const MxAsset *asset, double time, MxAnimationFrame *frame);

void mx_decode_image(const char *path, MxAssetPixels emit, void *context);

#endif
