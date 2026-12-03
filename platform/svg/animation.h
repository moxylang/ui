#ifndef MOXY_UI_ANIMATION_H
#define MOXY_UI_ANIMATION_H

#include <stdint.h>

typedef struct MxAnimation MxAnimation;
typedef struct {
  uint64_t id;
  uint32_t index, width, height;
  const uint8_t *pixels;
  double delay;
} MxAnimationFrame;

const MxAnimation *mx_animation_open(const char *path);
void mx_animation_close(const MxAnimation *animation);
/* The frame's pixels borrow the animation. Delay is the time until the next frame, in seconds. */
int mx_animation_frame(const MxAnimation *animation, double seconds, MxAnimationFrame *out);

#endif
