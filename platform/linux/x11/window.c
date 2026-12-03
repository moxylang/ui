#include "index.h"
#include "../access/index.h"
#include "../cursor.h"

#include <X11/Xatom.h>
#include <X11/Xcursor/Xcursor.h>
#include <X11/Xresource.h>
#include <X11/cursorfont.h>
#include <X11/extensions/Xrender.h>
#include <math.h>
#include <poll.h>
#include <string.h>

MxXServer mx_x11;
static XErrorHandler previous_error_handler;

static int report_xerror(Display *display, XErrorEvent *error) {
  if (display != mx_x11.display && previous_error_handler) return previous_error_handler(display, error);
  if (error->error_code != BadWindow) {
    char text[160];
    XGetErrorText(display, error->error_code, text, sizeof(text));
    g_printerr("Moxy UI X11: %s (request %d)\n", text, error->request_code);
  }
  return 0;
}

static float display_scale(Display *display) {
  const char *resources = XResourceManagerString(display);
  if (!resources) return 1;
  XrmInitialize();
  XrmDatabase db = XrmGetStringDatabase(resources);
  if (!db) return 1;
  char *type = NULL;
  XrmValue value = {0};
  double dpi = XrmGetResource(db, "Xft.dpi", "Xft.Dpi", &type, &value)
    ? g_ascii_strtod(value.addr, NULL) : 0;
  XrmDestroyDatabase(db);
  return isfinite(dpi) && dpi > 0 ? (float)(dpi / 96) : 1;
}

static bool prepare(void) {
  Display *display = XOpenDisplay(NULL);
  if (!display) return false;
  int screen = DefaultScreen(display);
  mx_x11 = (MxXServer){
    .display = display, .screen = screen, .root = RootWindow(display, screen),
    .scale = display_scale(display), .windows = XUniqueContext(),
  };
  previous_error_handler = XSetErrorHandler(report_xerror);
  char *names[AtomCount] = {
    "UTF8_STRING", "CLIPBOARD", "TARGETS", "TEXT", "COMPOUND_TEXT", "INCR", "MOXY_TRANSFER",
    "_NET_WM_NAME", "_NET_ACTIVE_WINDOW", "_NET_SUPPORTING_WM_CHECK",
    "WM_PROTOCOLS", "WM_DELETE_WINDOW", "XdndAware", "XdndEnter", "XdndPosition", "XdndStatus",
    "XdndLeave", "XdndDrop", "XdndFinished", "XdndSelection", "XdndTypeList", "XdndActionCopy",
    "text/uri-list", "text/plain;charset=utf-8", "text/plain", "XdndProxy", "TIMESTAMP",
    "XdndActionPrivate", "_NET_FRAME_EXTENTS", "_NET_SUPPORTED", "_NET_WM_STATE",
    "_NET_WM_STATE_MAXIMIZED_HORZ", "_NET_WM_STATE_MAXIMIZED_VERT", "_NET_WM_STATE_FULLSCREEN",
    "image/png", "_NET_WM_USER_TIME", "_NET_WM_MOVERESIZE", "_MOTIF_WM_HINTS",
    "_NET_CLIENT_LIST_STACKING",
  };
  XInternAtoms(display, names, AtomCount, False, mx_x11.atoms);
  char manager[32];
  g_snprintf(manager, sizeof(manager), "WM_S%d", screen);
  mx_x11.manager = XInternAtom(display, manager, False);
  g_snprintf(manager, sizeof(manager), "_NET_WM_CM_S%d", screen);
  mx_x11.compositor = XInternAtom(display, manager, False);
  mx_x11.clipboard_window = XCreateSimpleWindow(display, mx_x11.root, 0, 0, 1, 1, 0, 0, 0);
  XSelectInput(display, mx_x11.clipboard_window, PropertyChangeMask);
  mx_x11_displays_open();
  mx_x11_keys();
  mx_x11_watch_modifiers();
  mx_x11_im_open();
  return true;
}

static void shutdown(void) {
  Display *display = mx_x11.display;
  mx_x11_displays_close();
  for (int i = 0; i < MX_CURSOR_COUNT; i++) {
    if (mx_x11.cursors[i]) XFreeCursor(display, mx_x11.cursors[i]);
  }
  if (mx_x11.im) XCloseIM(mx_x11.im);
  XDestroyWindow(display, mx_x11.clipboard_window);
  XCloseDisplay(display);
  XSetErrorHandler(previous_error_handler);
  g_free(mx_x11.clipboard);
  g_clear_pointer(&mx_x11.clipboard_png, g_bytes_unref);
  g_free(mx_x11.paste);
  mx_x11 = (MxXServer){0};
}

static void set_title(MxWindow *window, const char *title) {
  Display *display = mx_x11.display;
  Window id = mx_x11_window(window)->id;
  XStoreName(display, id, title);
  XChangeProperty(display, id, mx_x11.atoms[NetName], mx_x11.atoms[Utf8], 8, PropModeReplace,
    (const unsigned char *)title, strlen(title));
}

static void fix_size(XSizeHints *hints, int width, int height) {
  hints->flags |= PMinSize | PMaxSize;
  hints->min_width = hints->max_width = width;
  hints->min_height = hints->max_height = height;
}

bool mx_x11_compositor_active(void) {
  return XGetSelectionOwner(mx_x11.display, mx_x11.compositor) != None;
}

static bool alpha_visual(XVisualInfo *selected) {
  XVisualInfo query = {.screen = mx_x11.screen, .depth = 32, .class = TrueColor};
  int count = 0;
  Display *display = mx_x11.display;
  XVisualInfo *visuals = XGetVisualInfo(display, VisualScreenMask | VisualDepthMask | VisualClassMask,
    &query, &count);
  bool found = false;
  for (int i = 0; visuals && i < count; ++i) {
    XRenderPictFormat *format = XRenderFindVisualFormat(display, visuals[i].visual);
    if (format && format->type == PictTypeDirect && format->direct.alphaMask) {
      *selected = visuals[i];
      found = true;
      break;
    }
  }
  if (visuals) XFree(visuals);
  return found;
}

bool mx_x11_transparent_windows_supported(void) {
  XVisualInfo visual;
  return mx_x11_compositor_active() && alpha_visual(&visual);
}

static bool open_window(MxWindow *window, MxGpu *device, float width, float height,
                        float min_width, float min_height, const MxWindowPlacement *placement) {
  Display *display = mx_x11.display;
  float scale = mx_x11.scale;
  bool client_titlebar = placement && placement->client_titlebar;
  int border = client_titlebar && !placement->fixed_size ? MX_RESIZE_MARGIN : 0;
  if (client_titlebar) {
    width += 2 * border;
    height += MX_TITLEBAR_HEIGHT + border;
    if (min_width > 0) min_width += 2 * border;
    if (min_height > 0) min_height += MX_TITLEBAR_HEIGHT + border;
  }
  int px = (int)CLAMP(width * scale, 1, 32767);
  int py = (int)CLAMP(height * scale, 1, 32767);
  int left = 0, top = 0;
  bool placed = placement && (placement->display_id || placement->has_origin);
  if (placed) {
    MxDisplayRect work = mx_x11_work_area(placement->display_id);
    float x = mx_window_offset(work.w, px / scale, placement->x, placement->has_origin);
    float y = mx_window_offset(work.h, py / scale, placement->y, placement->has_origin);
    left = (int)lroundf((work.x + x) * scale);
    top = (int)lroundf((work.y + y) * scale);
  }
  Colormap colormap = None;
  XVisualInfo visual = {0};
  Window id;
  if (placement && placement->background == MX_BACKGROUND_TRANSPARENT) {
    if (!mx_x11_compositor_active() || !alpha_visual(&visual)) return false;
    colormap = XCreateColormap(display, mx_x11.root, visual.visual, AllocNone);
    XSetWindowAttributes attrs = {.colormap = colormap, .background_pixel = 0, .border_pixel = 0};
    id = XCreateWindow(display, mx_x11.root, left, top, px, py, 0, visual.depth, InputOutput,
      visual.visual, CWColormap | CWBackPixel | CWBorderPixel, &attrs);
  } else {
    id = XCreateSimpleWindow(display, mx_x11.root, left, top, px, py, 0, 0, 0);
  }
  if (!id) {
    if (colormap) XFreeColormap(display, colormap);
    return false;
  }
  MxGpuTarget *target = mxg_surface(device, display, NULL, id, mx_x11.screen, visual.visualid);
  if (!target) {
    XDestroyWindow(display, id);
    if (colormap) XFreeColormap(display, colormap);
    return false;
  }

  MxXWindow *x = g_new0(MxXWindow, 1);
  *x = (MxXWindow){ .id = id, .width = px, .height = py, .mode_after_fullscreen = -1,
    .colormap = colormap,
    .fixed_size = placement && placement->fixed_size, .client_titlebar = client_titlebar };
  window->handle = x;
  window->target = target;
  XSaveContext(display, id, mx_x11.windows, (XPointer)window);
  XSelectInput(display, id, StructureNotifyMask | ExposureMask | FocusChangeMask | KeyPressMask |
    KeyReleaseMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | EnterWindowMask |
    LeaveWindowMask | PropertyChangeMask | VisibilityChangeMask);
  XSetWMProtocols(display, id, &mx_x11.atoms[WmDelete], 1);
  set_title(window, window->title);
  XClassHint app = { .res_name = "moxy", .res_class = "MoxyUI" };
  XSetClassHint(display, id, &app);
  if (client_titlebar) {
    const unsigned long motif_hints[5] = {2, 0, 0, 0, 0};
    XChangeProperty(display, id, mx_x11.atoms[MotifHints], mx_x11.atoms[MotifHints], 32,
      PropModeReplace, (const unsigned char *)motif_hints, G_N_ELEMENTS(motif_hints));
    x->chrome_maximize = !x->fixed_size && mx_x11_mode_supported(window, MX_MAXIMIZED);
  }
  if (placed || x->fixed_size || min_width > 0 || min_height > 0) {
    XSizeHints hints = {.flags = placed ? PPosition : 0, .x = left, .y = top};
    if (x->fixed_size) fix_size(&hints, px, py);
    else if (min_width > 0 || min_height > 0) {
      hints.flags |= PMinSize;
      hints.min_width = (int)CLAMP(min_width * scale, 1, 32767);
      hints.min_height = (int)CLAMP(min_height * scale, 1, 32767);
    }
    XSetWMNormalHints(display, id, &hints);
  }
  if (placement && placement->mode != MX_WINDOWED) mx_x11_initial_mode(window, placement->mode);
  mx_x11_ic_open(window);
  mx_x11_drag_offer(window);
  return true;
}

static bool managed(void) {
  Atom type;
  int format;
  unsigned long count, after;
  unsigned char *data = NULL;
  int status = XGetWindowProperty(mx_x11.display, mx_x11.root, mx_x11.atoms[NetSupported],
    0, 1, False, XA_WINDOW, &type, &format, &count, &after, &data);
  if (data) XFree(data);
  return status == Success && type == XA_WINDOW && format == 32 && count == 1;
}

static bool window_manager_present(void) {
  return XGetSelectionOwner(mx_x11.display, mx_x11.manager) != None || managed();
}

static bool x11_stack_ids(Window **ids, unsigned long *length) {
  Display *display = mx_x11.display;
  Window root = mx_x11.root;
  XWindowAttributes attrs;
  if (!XGetWindowAttributes(display, root, &attrs)) return false;
  if (!(attrs.all_event_masks & SubstructureRedirectMask) && !window_manager_present()) {
    Window parent, real_root;
    unsigned int count = 0;
    bool success = XQueryTree(display, root, &real_root, &parent, ids, &count) != 0;
    *length = count;
    return success;
  }
  Atom type;
  int format;
  unsigned long remainder;
  unsigned char *property = NULL;
  int status = XGetWindowProperty(display, root, mx_x11.atoms[NetStacking], 0, 65536,
    False, XA_WINDOW, &type, &format, length, &remainder, &property);
  *ids = (Window *)property;
  return status == Success && type == XA_WINDOW && format == 32 && remainder == 0;
}

static bool window_stack(void *context, MxWindowEmit emit) {
  Window *ids = NULL;
  unsigned long count = 0;
  bool success = x11_stack_ids(&ids, &count);
  if (success) {
    Display *display = mx_x11.display;
    while (count > 0) {
      Window id = ids[--count];
      XPointer data = NULL;
      if (XFindContext(display, id, mx_x11.windows, &data) != 0) continue;
      MxWindow *window = (MxWindow *)data;
      XWindowAttributes attrs;
      if (!window->closing && XGetWindowAttributes(display, id, &attrs) && attrs.map_state == IsViewable)
        emit(context, window->token);
    }
  }
  if (ids) XFree(ids);
  return success;
}

static bool manager_supports(Atom feature) {
  Atom type;
  int format;
  unsigned long count, after;
  unsigned char *data = NULL;
  int status = XGetWindowProperty(mx_x11.display, mx_x11.root, mx_x11.atoms[NetSupportedHints],
    0, 1024, False, XA_ATOM, &type, &format, &count, &after, &data);
  bool supported = false;
  if (status == Success && type == XA_ATOM && format == 32 && data) {
    const Atom *properties = (const Atom *)data;
    for (unsigned long i = 0; i < count && !supported; ++i)
      supported = properties[i] == feature;
  }
  if (data) XFree(data);
  return supported;
}

bool mx_x11_supports_unfocused_windows(void) {
  return !window_manager_present() || manager_supports(mx_x11.atoms[NetUserTime]);
}

bool mx_x11_supports_client_titlebar(void) {
  return window_manager_present() && manager_supports(mx_x11.atoms[NetMoveResize]);
}

static void clear_focus_hint(MxXWindow *window) {
  if (!window->initial_focus_hint) return;
  XDeleteProperty(mx_x11.display, window->id, mx_x11.atoms[NetUserTime]);
  window->initial_focus_hint = false;
}

static bool raise_window(MxWindow *window) {
  MxXWindow *native = mx_x11_window(window);
  Window id = native->id;
  if (!id) return false;
  clear_focus_hint(native);
  Display *display = mx_x11.display;
  XMapRaised(display, id);
  if (managed()) {
    XEvent event = { .xclient = { .type = ClientMessage, .display = display, .window = id,
      .message_type = mx_x11.atoms[NetActive], .format = 32, .data.l = {1, CurrentTime} }};
    XSendEvent(display, mx_x11.root, False, SubstructureRedirectMask | SubstructureNotifyMask, &event);
  } else {
    XSetInputFocus(display, id, RevertToParent, CurrentTime);
  }
  XFlush(display);
  return true;
}

static void show(MxWindow *window, bool activate) {
  MxXWindow *native = mx_x11_window(window);
  if (!activate) {
    const unsigned long no_activation = 0;
    XChangeProperty(mx_x11.display, native->id, mx_x11.atoms[NetUserTime], XA_CARDINAL, 32,
      PropModeReplace, (const unsigned char *)&no_activation, 1);
    native->initial_focus_hint = true;
  }
  XMapWindow(mx_x11.display, native->id);
  if (activate && !managed()) raise_window(window);
  else XFlush(mx_x11.display);
}

static bool minimize(MxWindow *window, bool request) {
  MxXWindow *native = mx_x11_window(window);
  if (!native->shown || !window_manager_present()) return false;
  if (!request) return true;
  bool queued = XIconifyWindow(mx_x11.display, native->id, mx_x11.screen) != 0;
  XFlush(mx_x11.display);
  return queued;
}

static int chrome(MxWindow *window, MxChromeInsets *insets) {
  MxXWindow *x = mx_x11_window(window);
  if (!x->client_titlebar || x->chrome_mode == MX_FULLSCREEN) return 0;
  int border = x->fixed_size || x->chrome_mode == MX_MAXIMIZED ? 0 : MX_RESIZE_MARGIN;
  if (insets) *insets = (MxChromeInsets){.top = MX_TITLEBAR_HEIGHT,
    .left = border, .right = border, .bottom = border};
  return MX_CHROME_CLIENT | MX_CHROME_MINIMIZE | (x->chrome_maximize ? MX_CHROME_MAXIMIZE : 0)
    | (x->chrome_mode == MX_MAXIMIZED ? MX_CHROME_MAXIMIZED : 0);
}

// _NET_WM_MOVERESIZE directions, in clockwise order from the upper left.
enum { EdgeTopLeft, EdgeTop, EdgeTopRight, EdgeRight, EdgeBottomRight,
  EdgeBottom, EdgeBottomLeft, EdgeLeft, MoveWindow };

static int resize_edge(MxXWindow *window, int x, int y) {
  if (!window->client_titlebar || window->fixed_size || window->chrome_mode != MX_WINDOWED ||
      x < 0 || y < 0 || x >= window->width || y >= window->height) return -1;
  float margin = MX_RESIZE_MARGIN * mx_x11.scale;
  bool left = x < margin, right = x >= window->width - margin;
  if (y < margin) return left ? EdgeTopLeft : right ? EdgeTopRight : EdgeTop;
  if (y >= window->height - margin) return left ? EdgeBottomLeft : right ? EdgeBottomRight : EdgeBottom;
  return left ? EdgeLeft : right ? EdgeRight : -1;
}

static bool move_resize(MxXWindow *window, const XButtonEvent *press, int direction) {
  XEvent event = {.xclient = {.type = ClientMessage, .display = mx_x11.display,
    .window = window->id, .message_type = mx_x11.atoms[NetMoveResize], .format = 32,
    .data.l = {press->x_root, press->y_root, direction, press->button, 1}}};
  XUngrabPointer(mx_x11.display, press->time);
  bool sent = XSendEvent(mx_x11.display, mx_x11.root, False,
    SubstructureNotifyMask | SubstructureRedirectMask, &event) != 0;
  XFlush(mx_x11.display);
  return sent;
}

static bool window_action(MxWindow *window, int action) {
  int flags = chrome(window, NULL);
  if (!flags) return false;
  if (action == MX_WINDOW_MINIMIZE) return minimize(window, true);
  if (action == MX_WINDOW_MAXIMIZE && (flags & MX_CHROME_MAXIMIZE))
    return mx_x11_set_mode(window, (flags & MX_CHROME_MAXIMIZED) ? MX_WINDOWED : MX_MAXIMIZED);
  MxXWindow *native = mx_x11_window(window);
  const XButtonEvent *press = mx_x11.press;
  return action == MX_WINDOW_MOVE && press && press->window == native->id && press->button == Button1 &&
    move_resize(native, press, MoveWindow);
}

static void destroy(MxWindow *window) {
  MxXWindow *x = mx_x11_window(window);
  mx_x11_drag_closed(window->token);
  if (x->input) XDestroyIC(x->input);
  if (x->preedit) g_string_free(x->preedit, TRUE);
  if (x->id) {
    XDeleteContext(mx_x11.display, x->id, mx_x11.windows);
    XDestroyWindow(mx_x11.display, x->id);
  }
  if (x->colormap) XFreeColormap(mx_x11.display, x->colormap);
  g_free(x);
}

static bool drawable(MxWindow *window, int *width, int *height, float *scale) {
  MxXWindow *x = mx_x11_window(window);
  *width = x->width;
  *height = x->height;
  *scale = mx_x11.scale;
  return x->shown;
}

static void geometry(MxWindow *window, int *left, int *top, int *width, int *height) {
  MxXWindow *x = mx_x11_window(window);
  if (width) *width = x->width;
  if (height) *height = x->height;
  if (x->id && (left || top)) {
    int a = 0, b = 0;
    Window child;
    XTranslateCoordinates(mx_x11.display, x->id, mx_x11.root, 0, 0, &a, &b, &child);
    if (left) *left = a;
    if (top) *top = b;
  }
}

static bool desktop_geometry(MxWindow *window, MxWindowGeometry *result) {
  MxXWindow *x = mx_x11_window(window);
  if (!x->id) return false;
  int left = 0, top = 0;
  geometry(window, &left, &top, NULL, NULL);
  Atom type;
  int format;
  unsigned long count, remaining;
  unsigned char *data = NULL;
  unsigned long extent[4] = {0};
  if (XGetWindowProperty(mx_x11.display, x->id, mx_x11.atoms[FrameExtents], 0, 4,
      False, XA_CARDINAL, &type, &format, &count, &remaining, &data) == Success &&
      type == XA_CARDINAL && format == 32 && count == 4 && data) {
    for (int i = 0; i < 4; i++) extent[i] = MIN(((unsigned long *)data)[i], 32767);
  }
  if (data) XFree(data);
  float scale = mx_x11.scale;
  MxChromeInsets insets = {0};
  chrome(window, &insets);
  *result = (MxWindowGeometry){
    .frame = {(left - (float)extent[0]) / scale, (top - (float)extent[2]) / scale,
      (x->width + extent[0] + extent[1]) / scale, (x->height + extent[2] + extent[3]) / scale},
    .content_width = MAX(0, x->width / scale - insets.left - insets.right),
    .content_height = MAX(0, x->height / scale - insets.top - insets.bottom), .has_origin = true};
  return true;
}

static bool resize(MxWindow *window, float width, float height) {
  float scale = mx_x11.scale;
  MxXWindow *native = mx_x11_window(window);
  MxChromeInsets insets = {0};
  chrome(window, &insets);
  width += insets.left + insets.right;
  height += insets.top + insets.bottom;
  int wide = lroundf(CLAMP(width * scale, 1, 32767));
  int high = lroundf(CLAMP(height * scale, 1, 32767));
  if (native->fixed_size) {
    XSizeHints hints = {0};
    long supplied;
    XGetWMNormalHints(mx_x11.display, native->id, &hints, &supplied);
    fix_size(&hints, wide, high);
    XSetWMNormalHints(mx_x11.display, native->id, &hints);
  }
  XResizeWindow(mx_x11.display, native->id, wide, high);
  XFlush(mx_x11.display);
  return true;
}

static float input_scale(MxWindow *window) {
  (void)window;
  return 1 / mx_x11.scale;
}

static Cursor load_cursor(int index) {
  Display *display = mx_x11.display;
  if (index == MX_CURSOR_HIDDEN) {
    Pixmap blank = XCreateBitmapFromData(display, mx_x11.root, "\0", 1, 1);
    if (!blank) return None;
    XColor color = {0};
    Cursor invisible = XCreatePixmapCursor(display, blank, blank, &color, &color, 0, 0);
    XFreePixmap(display, blank);
    return invisible;
  }
  static const unsigned glyphs[MX_CURSOR_COUNT] = {
    [MX_CURSOR_ARROW] = XC_left_ptr, [MX_CURSOR_POINTER] = XC_hand2,
    [MX_CURSOR_TEXT] = XC_xterm, [MX_CURSOR_CROSSHAIR] = XC_crosshair,
    [MX_CURSOR_OPEN_HAND] = XC_hand2, [MX_CURSOR_CLOSED_HAND] = XC_fleur,
    [MX_CURSOR_W] = XC_left_side, [MX_CURSOR_E] = XC_right_side, [MX_CURSOR_EW] = XC_sb_h_double_arrow,
    [MX_CURSOR_N] = XC_top_side, [MX_CURSOR_S] = XC_bottom_side, [MX_CURSOR_NS] = XC_sb_v_double_arrow,
    [MX_CURSOR_NWSE] = XC_top_left_corner, [MX_CURSOR_NESW] = XC_top_right_corner,
    [MX_CURSOR_COLUMN] = XC_sb_h_double_arrow, [MX_CURSOR_ROW] = XC_sb_v_double_arrow,
    [MX_CURSOR_VERTICAL_TEXT] = XC_xterm, [MX_CURSOR_FORBIDDEN] = XC_pirate,
    [MX_CURSOR_LINK] = XC_hand2, [MX_CURSOR_COPY] = XC_left_ptr, [MX_CURSOR_MENU] = XC_left_ptr,
  };
  Cursor icon = XcursorLibraryLoadCursor(display, mx_cursor_names[index]);
  if (!icon) icon = XcursorLibraryLoadCursor(display, mx_cursor_legacy[index]);
  return icon ? icon : XCreateFontCursor(display, glyphs[index]);
}

static void cursor(MxWindow *window, int index) {
  if (index < 0 || index >= MX_CURSOR_COUNT) return;
  MxXWindow *native = mx_x11_window(window);
  native->cursor = index;
  int edge = native->pointer_inside ? resize_edge(native, native->pointer_x, native->pointer_y) : -1;
  if (edge >= 0 && index != MX_CURSOR_HIDDEN) {
    static const int edge_cursors[] = {MX_CURSOR_NWSE, MX_CURSOR_NS, MX_CURSOR_NESW, MX_CURSOR_EW};
    index = edge_cursors[edge % 4];
  }
  if (!mx_x11.cursors[index]) mx_x11.cursors[index] = load_cursor(index);
  Cursor icon = mx_x11.cursors[index];
  if (native->applied_cursor == icon) return;
  native->applied_cursor = icon;
  XDefineCursor(mx_x11.display, native->id, icon);
  XFlush(mx_x11.display);
}

static void pointer_event(MxWindow *window, int kind, int x, int y, float dx, float dy,
                    int key, unsigned state) {
  float scale = input_scale(window);
  window->event(window->token, kind, x * scale, y * scale, dx, dy, key, mx_x11_modifiers(state), NULL);
}

static void button(MxWindow *window, XButtonEvent *event) {
  unsigned code = event->button;
  if (code >= 4 && code <= 7) {
    if (event->type == ButtonPress) {
      const float x[] = {0, 0, -40, 40};
      const float y[] = {40, -40, 0, 0};
      pointer_event(window, MX_SCROLL, event->x, event->y, x[code - 4], y[code - 4], 0, event->state);
    }
    return;
  }
  int key = code == Button1 ? 1 : code == Button3 ? 2 : 3;
  if (event->type == ButtonPress) {
    MxXWindow *native = mx_x11_window(window);
    int edge = key == 1 ? resize_edge(native, event->x, event->y) : -1;
    if (edge >= 0 && move_resize(native, event, edge)) return;
    mx_x11.press = event;
  }
  pointer_event(window, event->type == ButtonPress ? MX_DOWN : MX_UP, event->x, event->y,
    0, 0, key, event->state);
  mx_x11.press = NULL;
}

static void motion(MxWindow *window, XMotionEvent *event) {
  MxXWindow *x = mx_x11_window(window);
  float dx = x->pointer_inside ? (event->x - x->pointer_x) / mx_x11.scale : 0;
  float dy = x->pointer_inside ? (event->y - x->pointer_y) / mx_x11.scale : 0;
  x->pointer_x = event->x;
  x->pointer_y = event->y;
  x->pointer_inside = true;
  mx_x11.motion = event;
  pointer_event(window, MX_MOVE, event->x, event->y, dx, dy, (event->state & Button1Mask) ? 1 : 0,
    event->state);
  mx_x11.motion = NULL;
  if (x->client_titlebar) cursor(window, x->cursor);
}

static void event(XEvent *event) {
  if (mx_x11_display_event(event)) return;
  if (mx_x11_keyboard_event(event)) return;
  if (mx_x11_drag_source_event(event)) return;
  if (XFilterEvent(event, None)) return;
  if (event->type == SelectionRequest) { mx_x11_selection_request(&event->xselectionrequest); return; }
  if (event->type == SelectionClear) { mx_x11_selection_lost(&event->xselectionclear); return; }
  if (event->type == MappingNotify) {
    XRefreshKeyboardMapping(&event->xmapping);
    mx_x11_keys();
    mx_x11.keyboard_layout_dirty = true;
    return;
  }

  XPointer data = NULL;
  if (XFindContext(mx_x11.display, event->xany.window, mx_x11.windows, &data) != 0) return;
  MxWindow *w = (MxWindow *)data;
  if (w->closing) return;
  MxXWindow *x = mx_x11_window(w);
  switch (event->type) {
    case Expose: w->dirty = true; break;
    case MapNotify:
    case UnmapNotify:
      x->shown = event->type == MapNotify;
      if (x->client_titlebar) x->chrome_mode = mx_x11_window_mode(w);
      if (!x->shown) x->obscured = false;
      w->dirty = true;
      mx_ax_window_state(w->token, x->focused, x->shown);
      mx_window_set_visible(w, x->shown && !x->obscured);
      break;
    case VisibilityNotify:
      x->obscured = event->xvisibility.state == VisibilityFullyObscured;
      mx_window_set_visible(w, x->shown && !x->obscured);
      break;
    case ConfigureNotify:
      x->width = event->xconfigure.width;
      x->height = event->xconfigure.height;
      w->dirty = true;
      if (w->event) w->event(w->token, MX_GEOMETRY, 0, 0, 0, 0, 0, 0, NULL);
      break;
    case PropertyNotify:
      if (event->xproperty.atom == mx_x11.atoms[NetState]) {
        mx_x11_mode_changed(w);
        if (x->client_titlebar) x->chrome_mode = mx_x11_window_mode(w);
      }
      if (w->event && (event->xproperty.atom == mx_x11.atoms[FrameExtents] ||
          event->xproperty.atom == mx_x11.atoms[NetState]))
        w->event(w->token, MX_GEOMETRY, 0, 0, 0, 0, 0, 0, NULL);
      break;
    case FocusOut:
    case FocusIn:
      if (event->xfocus.detail == NotifyInferior || event->xfocus.mode == NotifyGrab ||
          event->xfocus.mode == NotifyUngrab) break;
      x->focused = event->type == FocusIn;
      if (x->focused) clear_focus_hint(x);
      if (x->focused) mx_x11.keyboard_token = w->token;
      else if (mx_x11.keyboard_token == w->token) mx_x11.keyboard_token = 0;
      memset(x->keys, 0, sizeof(x->keys));
      mx_x11_ic_focus(w, x->focused);
      mx_ax_window_state(w->token, x->focused, x->shown);
      w->event(w->token, x->focused ? MX_FOCUS : MX_BLUR, 0, 0, 0, 0, 0,
        x->focused ? mx_x11_keyboard_state() : 0, NULL);
      break;
    case MotionNotify: motion(w, &event->xmotion); break;
    case EnterNotify:
    case LeaveNotify:
      if (event->xcrossing.mode == NotifyNormal) {
        x->pointer_inside = event->type == EnterNotify;
        x->pointer_x = event->xcrossing.x;
        x->pointer_y = event->xcrossing.y;
        pointer_event(w, event->type == EnterNotify ? MX_MOVE : MX_LEAVE, event->xcrossing.x,
          event->xcrossing.y, 0, 0, (event->xcrossing.state & Button1Mask) ? 1 : 0,
          event->xcrossing.state);
      }
      break;
    case ButtonPress:
    case ButtonRelease: button(w, &event->xbutton); break;
    case KeyPress:
    case KeyRelease: mx_x11_key(w, &event->xkey); break;
    case ClientMessage:
      if (event->xclient.message_type == mx_x11.atoms[WmProtocols] &&
          (Atom)event->xclient.data.l[0] == mx_x11.atoms[WmDelete]) mx_request_window_close(w);
      else mx_x11_drag_event(w, &event->xclient);
      break;
    case DestroyNotify:
      XDeleteContext(mx_x11.display, x->id, mx_x11.windows);
      x->id = None;
      mxp_close(w->token);
      break;
  }
}

static void pump(int timeout) {
  Display *display = mx_x11.display;
  timeout = mx_x11_drag_timeout(timeout);
  if (!XPending(display) && timeout) {
    struct pollfd sockets[] = {
      { .fd = ConnectionNumber(display), .events = POLLIN },
      { .fd = mx_work_fd(), .events = POLLIN },
    };
    if (mx_desktop_poll(sockets, 2, timeout) < 0) return;
    if (sockets[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
      mxp_quit();
      return;
    }
  }
  while (XPending(display)) {
    XEvent next;
    XNextEvent(display, &next);
    event(&next);
  }
  if (mx_x11.keyboard_layout_dirty) mx_x11_keyboard_layout();
}

static void prompt_parent(MxWindow *window, int request) {
  char *parent = g_strdup_printf("x11:%lx", mx_x11_window(window)->id);
  mx_prompt_ready(request, parent);
  g_free(parent);
}

const MxHost mx_x11_host = {
  .prepare = prepare, .shutdown = shutdown,
  .keyboard_layout = mx_x11_keyboard_layout,
  .open = open_window, .show = show, .raise = raise_window, .destroy = destroy,
  .window_stack = window_stack,
  .chrome = chrome, .window_action = window_action,
  .drawable = drawable, .geometry = geometry, .input_scale = input_scale, .pump = pump,
  .desktop_geometry = desktop_geometry, .resize = resize, .set_title = set_title,
  .minimize = minimize,
  .mode = mx_x11_window_mode, .mode_supported = mx_x11_mode_supported, .set_mode = mx_x11_set_mode,
  .displays = mx_x11_displays, .window_display = mx_x11_window_display,
  .cursor = cursor, .drag_export = mx_x11_drag_export,
  .prompt_parent = prompt_parent,
  .clipboard_write = mx_x11_clipboard_write, .clipboard_read = mx_x11_clipboard_read,
  .image_clipboard = mx_x11_image_clipboard,
  .ime_enable = mx_x11_ime_enable, .ime_anchor = mx_x11_ime_anchor,
};
