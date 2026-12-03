#include "index.h"

#include <X11/Xatom.h>
#include <X11/extensions/Xrandr.h>
#include <math.h>

static GArray *displays;
static Atom current_desktop, work_area;
static int randr_event = -1;

static bool cardinals(Atom property, long offset, long length, unsigned long *values) {
  Atom type;
  int format;
  unsigned long count, rest;
  unsigned char *data = NULL;
  int result = XGetWindowProperty(mx_x11.display, mx_x11.root, property, offset, length,
    False, XA_CARDINAL, &type, &format, &count, &rest, &data);
  bool valid = result == Success && type == XA_CARDINAL && format == 32 &&
    count == (unsigned long)length && data;
  if (valid) {
    for (long i = 0; i < length; i++) values[i] = ((unsigned long *)data)[i];
  }
  if (data) XFree(data);
  return valid;
}

static MxDisplayRect intersect(MxDisplayRect a, MxDisplayRect b) {
  float x = fmaxf(a.x, b.x), y = fmaxf(a.y, b.y);
  return (MxDisplayRect){x, y,
    fmaxf(0, fminf(a.x + a.w, b.x + b.w) - x),
    fmaxf(0, fminf(a.y + a.h, b.y + b.h) - y)};
}

static void append(uint64_t id, char *name, MxDisplayRect bounds, MxDisplayRect work, bool primary) {
  float scale = mx_x11.scale;
  MxDisplayRect visible = intersect(bounds, work);
  if (visible.w <= 0 || visible.h <= 0) visible = bounds;
  MxDisplay display = {.id = id, .name = name, .scale = scale, .primary = primary,
    .bounds = {bounds.x / scale, bounds.y / scale, bounds.w / scale, bounds.h / scale},
    .visible_bounds = {visible.x / scale, visible.y / scale, visible.w / scale, visible.h / scale}};
  g_array_append_val(displays, display);
}

static void free_name(void *item) { g_free((char *)((MxDisplay *)item)->name); }

static void refresh(void) {
  g_array_set_size(displays, 0);
  Display *connection = mx_x11.display;
  int screen = mx_x11.screen;
  MxDisplayRect root = {0, 0, DisplayWidth(connection, screen), DisplayHeight(connection, screen)};
  MxDisplayRect work = root;
  unsigned long desktop = 0, area[4];
  cardinals(current_desktop, 0, 1, &desktop);
  if (desktop <= INT32_MAX / 4 && cardinals(work_area, (long)desktop * 4, 4, area)) {
    work = (MxDisplayRect){(int32_t)area[0], (int32_t)area[1], (int32_t)area[2], (int32_t)area[3]};
  }
  int count = 0;
  XRRMonitorInfo *monitors = randr_event >= 0
    ? XRRGetMonitors(connection, mx_x11.root, True, &count) : NULL;
  bool primary = false;
  for (int i = 0; monitors && i < count; i++) {
    XRRMonitorInfo m = monitors[i];
    if (m.width <= 0 || m.height <= 0 || !m.name) continue;
    char *label = XGetAtomName(connection, m.name);
    char *name = g_strdup(label ? label : "X11 display");
    if (label) XFree(label);
    append(m.name, name, (MxDisplayRect){m.x, m.y, m.width, m.height}, work, m.primary);
    primary |= m.primary;
  }
  if (monitors) XRRFreeMonitors(monitors);
  if (!displays->len) append((UINT64_C(1) << 32) | mx_x11.root, g_strdup("X11 screen"), root, work, true);
  else if (!primary) g_array_index(displays, MxDisplay, 0).primary = true;
}

void mx_x11_displays_open(void) {
  displays = g_array_new(FALSE, FALSE, sizeof(MxDisplay));
  g_array_set_clear_func(displays, free_name);
  Display *connection = mx_x11.display;
  current_desktop = XInternAtom(connection, "_NET_CURRENT_DESKTOP", False);
  work_area = XInternAtom(connection, "_NET_WORKAREA", False);
  XSelectInput(connection, mx_x11.root, PropertyChangeMask | StructureNotifyMask);
  int event, error, major, minor;
  if (XRRQueryExtension(connection, &event, &error) &&
      XRRQueryVersion(connection, &major, &minor) && (major > 1 || (major == 1 && minor >= 5))) {
    randr_event = event;
    XRRSelectInput(connection, mx_x11.root, RRScreenChangeNotifyMask | RRCrtcChangeNotifyMask |
      RROutputChangeNotifyMask | RRResourceChangeNotifyMask);
  }
  refresh();
}

void mx_x11_displays_close(void) {
  g_clear_pointer(&displays, g_array_unref);
  randr_event = -1;
}

bool mx_x11_display_event(XEvent *event) {
  bool screen = randr_event >= 0 && event->type == randr_event + RRScreenChangeNotify;
  bool monitor = randr_event >= 0 && event->type == randr_event + RRNotify;
  bool root = event->type == ConfigureNotify && event->xconfigure.window == mx_x11.root;
  bool work = event->type == PropertyNotify && event->xproperty.window == mx_x11.root &&
    (event->xproperty.atom == work_area || event->xproperty.atom == current_desktop);
  if (screen || root) XRRUpdateConfiguration(event);
  if (!screen && !monitor && !root && !work) return false;
  refresh();
  mx_displays_changed();
  return true;
}

void mx_x11_displays(void *context, MxDisplayEmit emit) {
  for (guint i = 0; i < displays->len; i++) emit(context, &g_array_index(displays, MxDisplay, i));
}

MxDisplayRect mx_x11_work_area(uint64_t id) {
  MxDisplayRect primary = {0};
  for (guint i = 0; i < displays->len; i++) {
    const MxDisplay *display = &g_array_index(displays, MxDisplay, i);
    if (id && display->id == id) return display->visible_bounds;
    if (display->primary) primary = display->visible_bounds;
  }
  return primary;
}

uint64_t mx_x11_window_display(MxWindow *window) {
  if (!displays->len || !mx_x11_window(window)->id) return 0;
  if (displays->len == 1) return g_array_index(displays, MxDisplay, 0).id;
  int x = 0, y = 0, width = 0, height = 0;
  mx_window_geometry(window, &x, &y, &width, &height);
  float scale = mx_x11.scale;
  MxDisplayRect frame = {x / scale, y / scale, width / scale, height / scale};
  float best_area = -1, nearest = INFINITY;
  uint64_t chosen = 0;
  for (guint i = 0; i < displays->len; i++) {
    const MxDisplay *display = &g_array_index(displays, MxDisplay, i);
    MxDisplayRect area = intersect(display->bounds, frame);
    float overlap = area.w * area.h;
    float dx = frame.x + (frame.w - display->bounds.w) / 2 - display->bounds.x;
    float dy = frame.y + (frame.h - display->bounds.h) / 2 - display->bounds.y;
    float distance = dx * dx + dy * dy;
    if (overlap > best_area || (overlap == best_area && distance < nearest)) {
      best_area = overlap;
      nearest = distance;
      chosen = display->id;
    }
  }
  return chosen;
}
