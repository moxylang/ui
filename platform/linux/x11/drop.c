#include "index.h"

#include <X11/Xatom.h>

void mx_x11_drag_offer(MxWindow *window) {
  unsigned long version = 5;
  XChangeProperty(mx_x11.display, mx_x11_window(window)->id, mx_x11.atoms[DndAware], XA_ATOM,
    32, PropModeReplace, (const unsigned char *)&version, 1);
}

static Atom text_type(const Atom *types, unsigned long count) {
  const Atom *a = mx_x11.atoms;
  const Atom order[] = {a[Utf8], a[PlainUtf8], a[Plain], XA_STRING};
  for (unsigned kind = 0; kind < G_N_ELEMENTS(order); kind++)
    for (unsigned long i = 0; i < count; i++)
      if (types[i] == order[kind]) return order[kind];
  return None;
}

static void clear_drag(MxWindow *window) {
  MxXWindow *x = mx_x11_window(window);
  x->drag_source = None;
  x->drag_file = x->drag_text = None;
  x->drag_accept = 0;
  window->event(window->token, MX_DROP_LEAVE, x->drag_x, x->drag_y, 0, 0, 0, 0, NULL);
}

static void enter(MxWindow *window, XClientMessageEvent *message) {
  MxXWindow *x = mx_x11_window(window);
  if (x->drag_source) clear_drag(window);
  x->drag_source = (Window)message->data.l[0];
  x->drag_version = (message->data.l[1] >> 24) & 255;
  if (x->drag_version < 3) return;
  Atom inline_types[] = {message->data.l[2], message->data.l[3], message->data.l[4]};
  unsigned char *data = NULL;
  const Atom *types = inline_types;
  unsigned long count = G_N_ELEMENTS(inline_types);
  if (message->data.l[1] & 1) {
    Atom actual;
    int format;
    unsigned long after;
    int result = XGetWindowProperty(mx_x11.display, x->drag_source, mx_x11.atoms[DndTypeList],
      0, INT32_MAX / 4, False, XA_ATOM, &actual, &format, &count, &after, &data);
    types = (const Atom *)data;
    if (result != Success || actual != XA_ATOM || format != 32 || after || !data) count = 0;
  }
  for (unsigned long i = 0; i < count; i++)
    if (types[i] == mx_x11.atoms[UriList]) x->drag_file = types[i];
  x->drag_text = text_type(types, count);
  if (data) XFree(data);
}

static void reply(MxXWindow *window, Atom kind, long flags, Atom action) {
  Display *display = mx_x11.display;
  XEvent event = {.xclient = {.type = ClientMessage, .display = display, .window = window->drag_source,
    .message_type = kind, .format = 32, .data.l = {window->id, flags, 0, 0, 0}}};
  event.xclient.data.l[kind == mx_x11.atoms[DndStatus] ? 4 : 2] = action;
  XSendEvent(display, window->drag_source, False, 0, &event);
  XFlush(display);
}

static void position(MxWindow *window, XClientMessageEvent *message) {
  MxXWindow *x = mx_x11_window(window);
  long point = message->data.l[2];
  int local_x = 0, local_y = 0;
  Window child;
  XTranslateCoordinates(mx_x11.display, mx_x11.root, x->id,
    (int16_t)(point >> 16), (int16_t)point, &local_x, &local_y, &child);
  x->drag_x = local_x / mx_x11.scale;
  x->drag_y = local_y / mx_x11.scale;
  int offered = (x->drag_file ? MX_ACCEPT_FILE : 0) | (x->drag_text ? MX_ACCEPT_TEXT : 0);
  x->drag_accept = offered & window->event(window->token, MX_DROP_OVER, x->drag_x, x->drag_y,
    0, 0, offered, 0, NULL);
  reply(x, mx_x11.atoms[DndStatus], x->drag_accept ? 3 : 2,
    x->drag_accept ? mx_x11.atoms[DndCopy] : None);
}

static void drop(MxWindow *window, XClientMessageEvent *message) {
  MxXWindow *x = mx_x11_window(window);
  bool handled = false;
  Atom selection = mx_x11.atoms[DndSelection];
  Time time = message->data.l[2];
  if (x->drag_accept & MX_ACCEPT_FILE) {
    char *text = mx_x11_selection(x->id, selection, x->drag_file, time);
    if (text) {
      handled = mx_drop_uris(window, x->drag_x, x->drag_y, text);
      g_free(text);
    }
  }
  if (!handled && (x->drag_accept & MX_ACCEPT_TEXT)) {
    char *text = mx_x11_selection(x->id, selection, x->drag_text, time);
    if (text) {
      handled = window->event(window->token, MX_DROP_TEXT, x->drag_x, x->drag_y,
        0, 0, 0, 0, text) != 0;
      g_free(text);
    }
  }
  if (x->drag_version >= 3) {
    bool success = handled && x->drag_version >= 5;
    reply(x, mx_x11.atoms[DndFinished], success, success ? mx_x11.atoms[DndCopy] : None);
  }
  clear_drag(window);
}

bool mx_x11_drag_event(MxWindow *window, XClientMessageEvent *event) {
  if (event->format != 32) return false;
  MxXWindow *x = mx_x11_window(window);
  Atom kind = event->message_type;
  Atom *a = mx_x11.atoms;
  if (kind == a[DndEnter]) { enter(window, event); return true; }
  if (!x->drag_source || x->drag_source != (Window)event->data.l[0]) return false;
  if (kind == a[DndPosition]) position(window, event);
  else if (kind == a[DndDrop]) drop(window, event);
  else if (kind == a[DndLeave]) clear_drag(window);
  else return false;
  return true;
}
