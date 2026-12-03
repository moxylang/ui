#include "index.h"

typedef void (*MxWinDispatch)(void *data, const char *id, int command, const char *value,
  long start, long end);

void mxa_begin(MxWinAccess *tree);
void mxa_end(MxWinAccess *tree);
void mxa_text_line(MxWinAccess *tree, long start, long end, long next, float x, float y, float height,
  float cx, float cy, float cw, float ch, float scale, int upstream, const char *text, void *shape);
void mxa_add(MxWinAccess *tree, const char *id, const char *parent, int role, const char *label, const char *value,
  float x, float y, float w, float h, int focused, int focusable, int disabled, long anchor, long caret);
void mxa_dispatch(MxWinAccess *tree, void *data, MxWinDispatch dispatch);

static void dispatch(void *data, const char *id, int command, const char *value,
  long start, long end) {
  MxWindow *w = data;
  if (w->closing) return;
  if (command == MX_AX_FOCUS && GetFocus() != w->hwnd) SetFocus(w->hwnd);
  if (!w->closing) w->access(w->token, id, command, value, start, end);
}

void mx_win_access_dispatch(MxWindow *w) {
  if (w->access_tree) mxa_dispatch(w->access_tree, w, dispatch);
}

void mxp_access_begin(int token) {
  MxWindow *w = mx_win_find(token);
  if (w && w->access_tree) mxa_begin(w->access_tree);
}

void mxp_access_end(int token) {
  MxWindow *w = mx_win_find(token);
  if (w && w->access_tree) mxa_end(w->access_tree);
}

int mxp_access_text_geometry(int token) {
  MxWindow *w = mx_win_find(token);
  return w && w->access_tree;
}

void mxp_access_text_line(int token, long start, long end, long next, float x, float y, float height,
    float cx, float cy, float cw, float ch, int upstream, const char *text, void *shape) {
  MxWindow *w = mx_win_find(token);
  if (w && w->access_tree)
    mxa_text_line(w->access_tree, start, end, next, x, y, height,
      cx, cy, cw, ch, w->scale, upstream, text, shape);
}

void mxp_access_add(int token, const char *id, const char *parent, int role, const char *label, const char *value,
  float x, float y, float width, float height, int focused, int focusable, int disabled,
  long anchor, long caret) {
  MxWindow *w = mx_win_find(token);
  if (!w || !w->access_tree) return;
  float scale = w->scale;
  mxa_add(w->access_tree, id, parent, role, label, value, x * scale, y * scale, width * scale,
    height * scale, focused, focusable, disabled, anchor, caret);
}
