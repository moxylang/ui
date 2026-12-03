#ifndef MOXY_WEB_FRAME_H
#define MOXY_WEB_FRAME_H

#include <stddef.h>

typedef struct {
  const void *items;
  size_t items_size;
  const void *edges;
  size_t edges_size;
  const void *batches;
  size_t batch_count;
  const void *textures;
  size_t texture_count;
} SceneData;

void *mxw_frame_begin(float scale);
int mxw_subpixel_available(void);
const SceneData *mxw_frame_finish(void);
void mxw_frame_destroy(void);

#endif
