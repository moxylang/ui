#ifndef MOXY_UI_PATH_TILES_H
#define MOXY_UI_PATH_TILES_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
  float bounds[4];
  uint32_t start, count;
  int32_t winding;
} MxPathTile;

size_t mx_path_tile_budget(void);
int mx_path_tile(const void *edges, size_t count, const void *rect, const void *clip,
  float half_stroke, float scale, int rule, size_t *budget, void *context,
  void (*emit)(void *, const MxPathTile *, size_t, const void *, size_t));

#endif
