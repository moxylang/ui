#include "index.h"

static unsigned edges(const MxWlWindow *w) {
  if (!w->client_frame || w->fixed_size || (w->layout & (MX_WL_MAXIMIZED | MX_WL_FULLSCREEN)))
    return 0;
  return (MX_WL_LEFT | MX_WL_RIGHT | MX_WL_TOP | MX_WL_BOTTOM) & ~w->layout;
}

int mx_wl_chrome(MxWindow *window, MxChromeInsets *insets) {
  MxWlWindow *w = mx_wl_window(window);
  if (!w->client_frame || (w->layout & MX_WL_FULLSCREEN)) {
    *insets = (MxChromeInsets){0};
    return 0;
  }
  unsigned border = edges(w);
  *insets = (MxChromeInsets){
    .top = MX_TITLEBAR_HEIGHT,
    .right = border & MX_WL_RIGHT ? MX_RESIZE_MARGIN : 0,
    .bottom = border & MX_WL_BOTTOM ? MX_RESIZE_MARGIN : 0,
    .left = border & MX_WL_LEFT ? MX_RESIZE_MARGIN : 0,
  };
  return MX_CHROME_CLIENT | (w->layout & MX_WL_MAXIMIZED ? MX_CHROME_MAXIMIZED : 0)
    | (w->capabilities & MX_WL_MINIMIZE ? MX_CHROME_MINIMIZE : 0)
    | (!w->fixed_size && (w->capabilities & MX_WL_MAXIMIZE) ? MX_CHROME_MAXIMIZE : 0);
}

void mx_wl_size_limits(MxWlWindow *w) {
  int extra_width = w->client_frame && !w->fixed_size ? 2 * MX_RESIZE_MARGIN : 0;
  int extra_height = w->client_frame ? MX_TITLEBAR_HEIGHT + (w->fixed_size ? 0 : MX_RESIZE_MARGIN) : 0;
  bool fixed = w->fixed_size && !w->layout;
  int minimum_width = fixed ? w->normal_width : w->min_width;
  int minimum_height = fixed ? w->normal_height : w->min_height;
  int width = minimum_width ? MIN(32767, minimum_width + extra_width) : 0;
  int height = minimum_height ? MIN(32767, minimum_height + extra_height) : 0;
  xdg_toplevel_set_min_size(w->toplevel, width, height);
  if (w->fixed_size) xdg_toplevel_set_max_size(w->toplevel, fixed ? width : 0, fixed ? height : 0);
}

int mx_wl_resize_edge(MxWindow *window, float x, float y) {
  MxWlWindow *w = mx_wl_window(window);
  unsigned border = edges(w);
  if (x < 0 || y < 0 || x >= w->width || y >= w->height) return XDG_TOPLEVEL_RESIZE_EDGE_NONE;
  // xdg-shell encodes the corners as the union of one horizontal and one vertical edge.
  int edge = XDG_TOPLEVEL_RESIZE_EDGE_NONE;
  if ((border & MX_WL_LEFT) && x < MX_RESIZE_MARGIN) edge |= XDG_TOPLEVEL_RESIZE_EDGE_LEFT;
  else if ((border & MX_WL_RIGHT) && x >= w->width - MX_RESIZE_MARGIN) edge |= XDG_TOPLEVEL_RESIZE_EDGE_RIGHT;
  if ((border & MX_WL_TOP) && y < MX_RESIZE_MARGIN) edge |= XDG_TOPLEVEL_RESIZE_EDGE_TOP;
  else if ((border & MX_WL_BOTTOM) && y >= w->height - MX_RESIZE_MARGIN) edge |= XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM;
  return edge;
}

static bool maximize(MxWindow *window) {
  MxWlWindow *w = mx_wl_window(window);
  if (w->fixed_size || !(w->capabilities & MX_WL_MAXIMIZE)) return false;
  return mx_wl_set_mode(window, w->layout & MX_WL_MAXIMIZED ? MX_WINDOWED : MX_MAXIMIZED);
}

bool mx_wl_minimize(MxWindow *window, bool request) {
  MxWlWindow *w = mx_wl_window(window);
  if (!w->configured || !(w->capabilities & MX_WL_MINIMIZE)) return false;
  if (request) {
    xdg_toplevel_set_minimized(w->toplevel);
    mx_wl_flush();
  }
  return true;
}

bool mx_wl_window_action(MxWindow *window, int action) {
  MxWlWindow *w = mx_wl_window(window);
  if (!w->client_frame || (w->layout & MX_WL_FULLSCREEN)) return false;
  bool pressed = mx_wl.pointed == window && mx_wl.seat && mx_wl.press;
  uint32_t serial = mx_wl.press_serial;
  switch (action) {
    case MX_WINDOW_MOVE:
      if (!pressed) return false;
      xdg_toplevel_move(w->toplevel, mx_wl.seat, serial);
      return true;
    case MX_WINDOW_MENU:
      if (!pressed || !(w->capabilities & MX_WL_MENU)) return false;
      xdg_toplevel_show_window_menu(w->toplevel, mx_wl.seat, serial, mx_wl.pointer_x, mx_wl.pointer_y);
      return true;
    case MX_WINDOW_MINIMIZE:
      return mx_wl_minimize(window, true);
    case MX_WINDOW_MAXIMIZE:
      return maximize(window);
    default:
      return false;
  }
}
