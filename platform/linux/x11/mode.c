#include "index.h"

#include <X11/Xatom.h>

enum { STATE = 1, HORIZONTAL = 2, VERTICAL = 4, FULL = 8 };

static unsigned state_atoms(Window window, Atom property) {
  Atom type;
  int format;
  unsigned long count, remaining;
  unsigned char *data = NULL;
  unsigned flags = 0;
  if (XGetWindowProperty(mx_x11.display, window, property, 0, 1024, False, XA_ATOM,
      &type, &format, &count, &remaining, &data) == Success &&
      type == XA_ATOM && format == 32 && data) {
    Atom *atoms = (Atom *)data;
    for (unsigned long i = 0; i < count; i++) {
      if (atoms[i] == mx_x11.atoms[NetState]) flags |= STATE;
      if (atoms[i] == mx_x11.atoms[NetMaxHorizontal]) flags |= HORIZONTAL;
      if (atoms[i] == mx_x11.atoms[NetMaxVertical]) flags |= VERTICAL;
      if (atoms[i] == mx_x11.atoms[NetFullscreen]) flags |= FULL;
    }
  }
  if (data) XFree(data);
  return flags;
}

int mx_x11_window_mode(MxWindow *window) {
  MxXWindow *native = mx_x11_window(window);
  if (!native->shown || !native->id) return MX_WINDOWED;
  unsigned flags = state_atoms(native->id, mx_x11.atoms[NetState]);
  if (flags & FULL) return MX_FULLSCREEN;
  return (flags & (HORIZONTAL | VERTICAL)) == (HORIZONTAL | VERTICAL) ? MX_MAXIMIZED : MX_WINDOWED;
}

bool mx_x11_mode_supported(MxWindow *window, int mode) {
  if (!mx_x11_window(window)->id) return false;
  if (mode == MX_WINDOWED) return true;
  unsigned flags = state_atoms(mx_x11.root, mx_x11.atoms[NetSupportedHints]);
  if (!(flags & STATE)) return false;
  if (mode == MX_MAXIMIZED) return (flags & (HORIZONTAL | VERTICAL)) == (HORIZONTAL | VERTICAL);
  return mode == MX_FULLSCREEN && (flags & FULL) != 0;
}

void mx_x11_initial_mode(MxWindow *window, int mode) {
  if (!mx_x11_mode_supported(window, mode)) return;
  if (mode == MX_WINDOWED) {
    XDeleteProperty(mx_x11.display, mx_x11_window(window)->id, mx_x11.atoms[NetState]);
    return;
  }
  Atom properties[] = {mx_x11.atoms[NetMaxHorizontal], mx_x11.atoms[NetMaxVertical]};
  if (mode == MX_FULLSCREEN) properties[0] = mx_x11.atoms[NetFullscreen];
  XChangeProperty(mx_x11.display, mx_x11_window(window)->id, mx_x11.atoms[NetState],
    XA_ATOM, 32, PropModeReplace, (const unsigned char *)properties, mode == MX_FULLSCREEN ? 1 : 2);
}

static void request(Window window, bool enabled, Atom first, Atom second) {
  XEvent event = {.xclient = {.type = ClientMessage, .display = mx_x11.display,
    .window = window, .message_type = mx_x11.atoms[NetState], .format = 32,
    .data.l = {enabled ? 1 : 0, (long)first, (long)second, 1, 0}}};
  XSendEvent(mx_x11.display, mx_x11.root, False,
    SubstructureRedirectMask | SubstructureNotifyMask, &event);
}

static void request_windowed_mode(Window window, int mode) {
  request(window, mode == MX_MAXIMIZED, mx_x11.atoms[NetMaxHorizontal], mx_x11.atoms[NetMaxVertical]);
}

void mx_x11_mode_changed(MxWindow *window) {
  MxXWindow *native = mx_x11_window(window);
  if (native->mode_after_fullscreen < 0 || mx_x11_window_mode(window) == MX_FULLSCREEN) return;
  request_windowed_mode(native->id, native->mode_after_fullscreen);
  native->mode_after_fullscreen = -1;
  XFlush(mx_x11.display);
}

bool mx_x11_set_mode(MxWindow *window, int mode) {
  if (!mx_x11_mode_supported(window, mode)) return false;
  if (!window->presented) {
    mx_x11_initial_mode(window, mode);
    return true;
  }
  MxXWindow *native = mx_x11_window(window);
  native->mode_after_fullscreen = -1;
  if (mode == MX_FULLSCREEN) {
    request(native->id, true, mx_x11.atoms[NetFullscreen], None);
  } else {
    request(native->id, false, mx_x11.atoms[NetFullscreen], None);
    if (mx_x11_window_mode(window) == MX_FULLSCREEN) native->mode_after_fullscreen = mode;
    else request_windowed_mode(native->id, mode);
  }
  XFlush(mx_x11.display);
  return true;
}
