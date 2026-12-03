#ifndef MOXY_UI_FRAME_CLOCK_H
#define MOXY_UI_FRAME_CLOCK_H

#include <math.h>

typedef struct {
  double due;
  double interval;
} MxFrameClock;

static inline void mx_frame_rate(MxFrameClock *clock, double hz) {
  double interval = isfinite(hz) && hz >= 1 ? 1.0 / hz : 1.0 / 60;
  if (clock->interval == interval) return;
  clock->interval = interval;
  clock->due = 0;
}

static inline void mx_frame_tick(MxFrameClock *clock, double now) {
  double due = clock->due;
  double next = due + clock->interval;
  // Preserve phase through a short scheduler delay, and skip missed ticks.
  clock->due = (due > 0 && due <= now && next > now) ? next : now + clock->interval;
}

#endif
