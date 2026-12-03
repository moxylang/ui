#ifndef MOXY_UI_LINUX_TYPE_H
#define MOXY_UI_LINUX_TYPE_H

void mxt_reset(void);
void mxt_text_segment(const char *text, long byte, int word, long *from, long *to);
void mxt_access_cells(const char *text, void *shape, void *context,
  void (*emit)(void *, long, long, float, float));

#endif
