#ifndef MOXY_UI_SVG_H
#define MOXY_UI_SVG_H

#include <stddef.h>
#include <stdint.h>

int mx_svg_raster(const char *source, int inline_data, uint32_t width, uint32_t height,
                  int fit, float logical_width, float logical_height, uint8_t *pixels, size_t length);

#endif
