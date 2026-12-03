#include "index.h"

#include <X11/Xatom.h>
#include <X11/Xcursor/Xcursor.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <string.h>

typedef struct {
  Window window, recipient;
  unsigned version;
} Destination;

static struct {
  Window window;
  Cursor cursors[2];
  int token;
  Destination target;
  char *text, *uri;
  Atom types[4];
  int count, x, y;
  Time start, time;
  gint64 deadline;
  bool waiting, changed, accepted, released, dropped;
} drag;

static const unsigned events = PointerMotionMask | ButtonReleaseMask | ButtonPressMask;

static Cursor drag_cursor(bool accepted) {
  Cursor *cursor = &drag.cursors[accepted];
  Display *display = mx_x11.display;
  if (!*cursor) *cursor = XcursorLibraryLoadCursor(display, accepted ? "dnd-copy" : "dnd-none");
  if (!*cursor) *cursor = XCreateFontCursor(display, accepted ? XC_plus : XC_X_cursor);
  return *cursor;
}

static void accept(bool accepted) {
  if (drag.accepted == accepted) return;
  drag.accepted = accepted;
  if (drag.released) return;
  XChangeActivePointerGrab(mx_x11.display, events, drag_cursor(accepted), CurrentTime);
  XFlush(mx_x11.display);
}

static void free_cursors(void) {
  for (unsigned i = 0; i < G_N_ELEMENTS(drag.cursors); i++) {
    if (drag.cursors[i]) XFreeCursor(mx_x11.display, drag.cursors[i]);
  }
}

static unsigned long property(Window window, Atom key, Atom type) {
  Atom actual = None;
  int format = 0;
  unsigned long count = 0, remaining = 0, value = 0;
  unsigned char *data = NULL;
  if (XGetWindowProperty(mx_x11.display, window, key, 0, 1, False, type,
      &actual, &format, &count, &remaining, &data) == Success &&
      actual == type && format == 32 && count == 1 && data) value = *(unsigned long *)data;
  if (data) XFree(data);
  return value;
}

static Destination under_pointer(int x, int y) {
  Display *display = mx_x11.display;
  Window window = mx_x11.root;
  for (;;) {
    Window child = None;
    int local_x, local_y;
    if (!XTranslateCoordinates(display, mx_x11.root, window, x, y, &local_x, &local_y, &child) ||
        !child || child == window) return (Destination){0};
    window = child;
    Window proxy = property(window, mx_x11.atoms[DndProxy], XA_WINDOW);
    if (proxy && property(proxy, mx_x11.atoms[DndProxy], XA_WINDOW) != proxy) proxy = None;
    Window recipient = proxy ? proxy : window;
    unsigned long version = property(recipient, mx_x11.atoms[DndAware], XA_ATOM);
    if (version >= 3) return (Destination){window, recipient, (unsigned)MIN(version, 5)};
  }
}

static void send(Atom message, long a, long b, long c, long d) {
  Display *display = mx_x11.display;
  XEvent event = {.xclient = {.type = ClientMessage, .display = display,
    .window = drag.target.window, .message_type = message, .format = 32,
    .data.l = {drag.window, a, b, c, d}}};
  XSendEvent(display, drag.target.recipient, False, NoEventMask, &event);
  XFlush(display);
}

static void leave_source(int token) {
  MxWindow *window = mx_find_window(token);
  if (window) window->event(token, MX_LEAVE, 0, 0, 0, 0, 0, 0, NULL);
}

static void ungrab(void) {
  if (drag.released) return;
  drag.released = true;
  XUngrabPointer(mx_x11.display, CurrentTime);
  XUngrabKeyboard(mx_x11.display, CurrentTime);
  XFlush(mx_x11.display);
}

static void reset(bool notify) {
  Display *display = mx_x11.display;
  Atom selection = mx_x11.atoms[DndSelection];
  if (notify && drag.target.window && !drag.dropped) send(mx_x11.atoms[DndLeave], 0, 0, 0, 0);
  int left = notify && !drag.released ? drag.token : 0;
  ungrab();
  if (XGetSelectionOwner(display, selection) == drag.window)
    XSetSelectionOwner(display, selection, None, CurrentTime);
  XDeleteProperty(display, drag.window, mx_x11.atoms[DndTypeList]);
  g_free(drag.text);
  g_free(drag.uri);
  free_cursors();
  memset(&drag, 0, sizeof(drag));
  XFlush(display);
  if (left) leave_source(left);
}

static void position(void) {
  if (!drag.target.window || drag.waiting || !drag.changed) return;
  drag.waiting = true;
  drag.changed = false;
  unsigned long packed = ((unsigned long)(uint16_t)drag.x << 16) | (uint16_t)drag.y;
  send(mx_x11.atoms[DndPosition], 0, packed, drag.time, mx_x11.atoms[DndCopy]);
}

static void move(int x, int y, Time time) {
  Destination target = under_pointer(x, y);
  if (drag.target.window != target.window || drag.target.recipient != target.recipient) {
    if (drag.target.window) send(mx_x11.atoms[DndLeave], 0, 0, 0, 0);
    drag.target = target;
    drag.waiting = false;
    accept(false);
    if (target.window) {
      long flags = ((long)target.version << 24) | (drag.count > 3);
      send(mx_x11.atoms[DndEnter], flags, drag.types[0], drag.types[1], drag.types[2]);
    }
  }
  drag.x = x;
  drag.y = y;
  drag.time = time;
  drag.changed = true;
  position();
}

static void drop(void) {
  if (drag.waiting || drag.changed) return;
  if (!drag.accepted || !drag.target.window) {
    reset(true);
    return;
  }
  drag.dropped = true;
  drag.deadline = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
  send(mx_x11.atoms[DndDrop], 0, drag.time, 0, 0);
}

bool mx_x11_drag_export(MxWindow *window, const char *text, const char *file) {
  const XMotionEvent *motion = mx_x11.motion;
  Display *display = mx_x11.display;
  Window id = mx_x11_window(window)->id;
  if (!motion || motion->window != id || !(motion->state & Button1Mask) ||
      drag.window || (!text && !file)) return false;
  char *uri = mx_drag_file_uri(file);
  if (file && !uri) return false;
  Time time = motion->time;
  if (XGrabKeyboard(display, id, False, GrabModeAsync, GrabModeAsync, time) != GrabSuccess) {
    g_free(uri);
    return false;
  }
  if (XGrabPointer(display, id, False, events, GrabModeAsync, GrabModeAsync, None,
      drag_cursor(false), time) != GrabSuccess) {
    XUngrabKeyboard(display, CurrentTime);
    g_free(uri);
    free_cursors();
    memset(&drag, 0, sizeof(drag));
    return false;
  }
  drag.window = id;
  drag.token = window->token;
  drag.start = time;
  drag.text = text ? g_utf8_make_valid(text, -1) : NULL;
  drag.uri = uri;
  Atom *a = mx_x11.atoms;
  if (uri) drag.types[drag.count++] = a[UriList];
  if (text) {
    drag.types[drag.count++] = a[Utf8];
    drag.types[drag.count++] = a[PlainUtf8];
    drag.types[drag.count++] = a[Plain];
  }
  XSetSelectionOwner(display, a[DndSelection], id, time);
  if (XGetSelectionOwner(display, a[DndSelection]) != id) {
    reset(false);
    return false;
  }
  XChangeProperty(display, id, a[DndTypeList], XA_ATOM, 32, PropModeReplace,
    (const unsigned char *)drag.types, drag.count);
  move(motion->x_root, motion->y_root, time);
  return true;
}

bool mx_x11_drag_source_event(XEvent *event) {
  if (!drag.window || event->xany.window != drag.window) return false;
  Atom *a = mx_x11.atoms;
  if (event->type == ClientMessage && event->xclient.format == 32) {
    XClientMessageEvent *client = &event->xclient;
    if (client->message_type == a[DndStatus]) {
      if (drag.waiting && (Window)client->data.l[0] == drag.target.window) {
        drag.waiting = false;
        Atom action = client->data.l[4];
        accept((client->data.l[1] & 1) && (action == a[DndCopy] || action == a[DndPrivate]));
        position();
        if (drag.released) drop();
      }
      return true;
    }
    if (client->message_type == a[DndFinished]) {
      if (drag.dropped && (Window)client->data.l[0] == drag.target.window) reset(false);
      return true;
    }
  }
  if (drag.released) return false;
  switch (event->type) {
    case MotionNotify:
      move(event->xmotion.x_root, event->xmotion.y_root, event->xmotion.time);
      return true;
    case ButtonRelease:
      if (event->xbutton.button == Button1) {
        int token = drag.token;
        if (drag.x != event->xbutton.x_root || drag.y != event->xbutton.y_root)
          move(event->xbutton.x_root, event->xbutton.y_root, event->xbutton.time);
        drag.time = event->xbutton.time;
        ungrab();
        if (!drag.target.window) reset(false);
        else {
          drag.deadline = g_get_monotonic_time() + G_TIME_SPAN_SECOND;
          drop();
        }
        leave_source(token);
      }
      return true;
    case KeyPress:
      if (XLookupKeysym(&event->xkey, 0) == XK_Escape) reset(true);
      return true;
    case KeyRelease:
    case ButtonPress: return true;
    default: return false;
  }
}

bool mx_x11_drag_selection(const XSelectionRequestEvent *request, Atom property_atom) {
  Atom *a = mx_x11.atoms;
  Display *display = mx_x11.display;
  if (!drag.window || request->owner != drag.window || request->selection != a[DndSelection])
    return false;
  Atom target = request->target;
  if (target == a[Targets]) {
    Atom list[6] = {a[Targets], a[Timestamp]};
    memcpy(&list[2], drag.types, (size_t)drag.count * sizeof(Atom));
    XChangeProperty(display, request->requestor, property_atom, XA_ATOM, 32, PropModeReplace,
      (const unsigned char *)list, drag.count + 2);
    return true;
  }
  if (target == a[Timestamp]) {
    unsigned long time = drag.start;
    XChangeProperty(display, request->requestor, property_atom, XA_INTEGER, 32, PropModeReplace,
      (const unsigned char *)&time, 1);
    return true;
  }
  const char *bytes = target == a[UriList] ? drag.uri
    : target == a[Utf8] || target == a[PlainUtf8] || target == a[Plain] ? drag.text : NULL;
  if (!bytes) return false;
  mx_x11_property_text(request->requestor, property_atom, target,
    (const unsigned char *)bytes, strlen(bytes));
  return true;
}

void mx_x11_drag_lost(const XSelectionClearEvent *event) {
  if (drag.window && event->window == drag.window && event->selection == mx_x11.atoms[DndSelection] &&
      XGetSelectionOwner(mx_x11.display, event->selection) != drag.window) reset(true);
}

void mx_x11_drag_closed(int token) {
  if (drag.window && drag.token == token) reset(true);
}

int mx_x11_drag_timeout(int timeout) {
  if (!drag.deadline) return timeout;
  gint64 left = drag.deadline - g_get_monotonic_time();
  if (left <= 0) {
    reset(true);
    return timeout;
  }
  int wait = (int)((left + 999) / 1000);
  return timeout < 0 ? wait : MIN(timeout, wait);
}
