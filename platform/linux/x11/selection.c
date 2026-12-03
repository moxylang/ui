#include "index.h"

#include <X11/Xatom.h>
#include <errno.h>
#include <poll.h>
#include <string.h>

static void set_owner(void) {
  XSetSelectionOwner(mx_x11.display, mx_x11.atoms[Clipboard], mx_x11.clipboard_window, CurrentTime);
  XFlush(mx_x11.display);
}

static void clear_clipboard(void) {
  g_clear_pointer(&mx_x11.clipboard, g_free);
  g_clear_pointer(&mx_x11.clipboard_png, g_bytes_unref);
}

void mx_x11_clipboard_write(const char *text) {
  clear_clipboard();
  mx_x11.clipboard = g_utf8_make_valid(text ? text : "", -1);
  set_owner();
}

void mx_x11_selection_lost(XSelectionClearEvent *event) {
  mx_x11_drag_lost(event);
  if (event->selection == mx_x11.atoms[Clipboard] &&
      XGetSelectionOwner(mx_x11.display, event->selection) != mx_x11.clipboard_window) {
    clear_clipboard();
  }
}

void mx_x11_property_text(Window window, Atom property, Atom type, const unsigned char *text,
                         size_t length) {
  if (!length) text = (const unsigned char *)"";
  // leave room for the X request header, even on servers with small request limits.
  unsigned long maximum = XMaxRequestSize(mx_x11.display);
  size_t chunk = (maximum > 16 ? maximum - 16 : 1) * 4;
  for (size_t at = 0;;) {
    int count = (int)MIN(length - at, chunk);
    XChangeProperty(mx_x11.display, window, property, type, 8, at ? PropModeAppend : PropModeReplace,
      text + at, count);
    at += count;
    if (at == length) break;
  }
}

void mx_x11_selection_request(XSelectionRequestEvent *request) {
  Display *display = mx_x11.display;
  Atom property = request->property ? request->property : request->target;
  Atom type = request->target;
  const char *text = mx_x11.clipboard;
  Atom *atoms = mx_x11.atoms;
  GBytes *png = mx_x11.clipboard_png;
  bool offered = (text || png) && request->selection == atoms[Clipboard] &&
    request->owner == mx_x11.clipboard_window;
  bool accepted = mx_x11_drag_selection(request, property);
  if (offered && type == atoms[Targets]) {
    Atom choices[] = {atoms[Targets], atoms[Utf8], atoms[Text], atoms[CompoundText], XA_STRING};
    Atom images[] = {atoms[Targets], atoms[Png]};
    XChangeProperty(display, request->requestor, property, XA_ATOM, 32, PropModeReplace,
      (const unsigned char *)(png ? images : choices),
      png ? G_N_ELEMENTS(images) : G_N_ELEMENTS(choices));
    accepted = true;
  } else if (offered && png && type == atoms[Png]) {
    gsize length = 0;
    const uint8_t *data = g_bytes_get_data(png, &length);
    mx_x11_property_text(request->requestor, property, type, data, length);
    accepted = true;
  } else if (offered && text && type == atoms[Utf8]) {
    mx_x11_property_text(request->requestor, property, type, (const unsigned char *)text, strlen(text));
    accepted = true;
  } else if (offered && text && (type == atoms[Text] || type == atoms[CompoundText] || type == XA_STRING)) {
    XICCEncodingStyle encoding = type == atoms[CompoundText] ? XCompoundTextStyle
      : type == XA_STRING ? XStringStyle : XStdICCTextStyle;
    char *value = (char *)text;
    XTextProperty encoded = {0};
    if (Xutf8TextListToTextProperty(display, &value, 1, encoding, &encoded) >= Success) {
      mx_x11_property_text(request->requestor, property, encoded.encoding, encoded.value, encoded.nitems);
      accepted = true;
    }
    if (encoded.value) XFree(encoded.value);
  }

  XEvent reply = { .xselection = { .type = SelectionNotify, .display = display,
    .requestor = request->requestor, .selection = request->selection,
    .target = type, .property = accepted ? property : None, .time = request->time }};
  XSendEvent(display, request->requestor, False, 0, &reply);
  XFlush(display);
}

typedef struct {
  Window window;
  Atom selection, target, property;
  bool incremental;
} TransferWait;

static Bool transfer_event(Display *display, XEvent *event, XPointer data) {
  (void)display;
  TransferWait *wait = (TransferWait *)data;
  switch (event->type) {
    case SelectionRequest:
    case SelectionClear: return True;
    case SelectionNotify:
      return !wait->incremental && event->xselection.requestor == wait->window &&
        event->xselection.selection == wait->selection && event->xselection.target == wait->target;
    case PropertyNotify:
      return wait->incremental && event->xproperty.window == wait->window &&
        event->xproperty.atom == wait->property && event->xproperty.state == PropertyNewValue;
    default: return False;
  }
}

static bool wait_for(TransferWait *wanted, XEvent *event, gint64 deadline) {
  Display *display = mx_x11.display;
  while (g_get_monotonic_time() < deadline) {
    while (XCheckIfEvent(display, event, transfer_event, (XPointer)wanted)) {
      if (event->type == SelectionRequest) mx_x11_selection_request(&event->xselectionrequest);
      else if (event->type == SelectionClear) mx_x11_selection_lost(&event->xselectionclear);
      else return true;
    }
    struct pollfd socket = {.fd = ConnectionNumber(display), .events = POLLIN};
    gint64 left = deadline - g_get_monotonic_time();
    if (left <= 0) break;
    // Xlib may have queued a reply even if the socket has no readable bytes.
    int result = poll(&socket, 1, (int)MIN(25, (left + 999) / 1000));
    if (result < 0 && errno == EINTR) continue;
    if (result < 0 || (socket.revents & (POLLERR | POLLHUP | POLLNVAL))) break;
  }
  return false;
}

static bool read_property(Window window, Atom property, XTextProperty *text, bool binary) {
  unsigned long after;
  memset(text, 0, sizeof(*text));
  long limit = binary ? MX_CLIPBOARD_LIMIT / 4 : INT32_MAX / 4;
  int status = XGetWindowProperty(mx_x11.display, window, property, 0, limit, False,
    AnyPropertyType, &text->encoding, &text->format, &text->nitems, &after, &text->value);
  return status == Success && after == 0 && text->encoding != None;
}

static char *decode_text(XTextProperty *text) {
  if (text->format != 8) return NULL;
  if (!text->nitems) return g_strdup("");
  if (text->encoding == XA_STRING || text->encoding == mx_x11.atoms[CompoundText] ||
      text->encoding == mx_x11.atoms[Text]) {
    char **list = NULL;
    int count = 0;
    char *value = NULL;
    if (Xutf8TextPropertyToTextList(mx_x11.display, text, &list, &count) >= Success && count > 0) {
      value = g_strdup(list[0]);
    }
    if (list) XFreeStringList(list);
    return value;
  }
  if (g_utf8_validate((const char *)text->value, text->nitems, NULL))
    return g_strndup((const char *)text->value, text->nitems);
  return g_convert((const char *)text->value, text->nitems, "UTF-8", "ISO-8859-1", NULL, NULL, NULL);
}

static char *selection_value(XTextProperty *data, size_t *length) {
  if (!length) return decode_text(data);
  if (data->encoding != mx_x11.atoms[Png] || data->format != 8 || !data->nitems) return NULL;
  *length = data->nitems;
  return g_memdup2(data->value, *length);
}

static char *incremental(TransferWait *wanted, gint64 deadline, size_t *length) {
  Display *display = mx_x11.display;
  GString *bytes = g_string_new(NULL);
  Atom encoding = None;
  char *result = NULL;
  wanted->incremental = true;

  // discard the notification for the INCR header before asking for its first chunk.
  for (;;) {
    XEvent stale;
    if (!XCheckIfEvent(display, &stale, transfer_event, (XPointer)wanted)) break;
    if (stale.type == SelectionRequest) mx_x11_selection_request(&stale.xselectionrequest);
    if (stale.type == SelectionClear) mx_x11_selection_lost(&stale.xselectionclear);
  }
  XDeleteProperty(display, wanted->window, wanted->property);
  XFlush(display);

  XEvent event;
  while (wait_for(wanted, &event, deadline)) {
    XTextProperty chunk;
    bool read = read_property(wanted->window, wanted->property, &chunk, length != NULL);
    XDeleteProperty(display, wanted->window, wanted->property);
    XFlush(display);
    if (!read || chunk.format != 8 || (encoding != None && chunk.encoding != encoding) ||
        (length && chunk.nitems > MX_CLIPBOARD_LIMIT - bytes->len)) {
      if (chunk.value) XFree(chunk.value);
      break;
    }
    encoding = chunk.encoding;
    bool finished = chunk.nitems == 0;
    if (!finished) g_string_append_len(bytes, (const char *)chunk.value, chunk.nitems);
    XFree(chunk.value);
    if (finished) {
      XTextProperty complete = {.encoding = encoding, .format = 8, .nitems = bytes->len,
        .value = (unsigned char *)bytes->str};
      result = selection_value(&complete, length);
      break;
    }
  }
  g_string_free(bytes, TRUE);
  return result;
}

static char *request_selection(Window window, Atom selection, Atom target, Time time,
                               size_t *length) {
  Display *display = mx_x11.display;
  TransferWait wanted = {.window = window, .selection = selection, .target = target,
    .property = mx_x11.atoms[Transfer]};
  XDeleteProperty(display, window, wanted.property);
  XConvertSelection(display, selection, target, wanted.property, window, time);
  XFlush(display);
  gint64 deadline = g_get_monotonic_time() + G_TIME_SPAN_SECOND;
  XEvent reply;
  if (!wait_for(&wanted, &reply, deadline) || reply.xselection.property != wanted.property) return NULL;
  XTextProperty property;
  bool read = read_property(window, wanted.property, &property, length != NULL);
  char *text = NULL;
  if (read) {
    text = property.encoding == mx_x11.atoms[Incr]
      ? incremental(&wanted, deadline, length) : selection_value(&property, length);
  }
  if (property.value) XFree(property.value);
  XDeleteProperty(display, window, wanted.property);
  return text;
}

char *mx_x11_selection(Window window, Atom selection, Atom target, Time time) {
  return request_selection(window, selection, target, time, NULL);
}

const char *mx_x11_clipboard_read(void) {
  Display *display = mx_x11.display;
  Atom selection = mx_x11.atoms[Clipboard];
  Window owner = XGetSelectionOwner(display, selection);
  if (owner == mx_x11.clipboard_window) return mx_x11.clipboard;
  g_clear_pointer(&mx_x11.paste, g_free);
  if (!owner) return NULL;
  Window requestor = XCreateSimpleWindow(display, mx_x11.root, 0, 0, 1, 1, 0, 0, 0);
  XSelectInput(display, requestor, PropertyChangeMask);
  mx_x11.paste = mx_x11_selection(requestor, selection, mx_x11.atoms[Utf8], CurrentTime);
  if (!mx_x11.paste) mx_x11.paste = mx_x11_selection(requestor, selection, XA_STRING, CurrentTime);
  XDestroyWindow(display, requestor);
  return mx_x11.paste;
}

void mx_x11_image_clipboard(int request, const uint8_t *png, size_t length,
                            MxClipboardResult complete) {
  if (png) {
    clear_clipboard();
    mx_x11.clipboard_png = g_bytes_new(png, length);
    set_owner();
    complete(request, MX_CLIP_PNG, NULL, 0);
    return;
  }
  Display *display = mx_x11.display;
  Atom selection = mx_x11.atoms[Clipboard];
  Window owner = XGetSelectionOwner(display, selection);
  GBytes *bytes = NULL;
  if (owner == mx_x11.clipboard_window && mx_x11.clipboard_png) {
    bytes = g_bytes_ref(mx_x11.clipboard_png);
  } else if (owner && owner != mx_x11.clipboard_window) {
    Window from = XCreateSimpleWindow(display, mx_x11.root, 0, 0, 1, 1, 0, 0, 0);
    XSelectInput(display, from, PropertyChangeMask);
    char *received = request_selection(from, selection, mx_x11.atoms[Png], CurrentTime, &length);
    XDestroyWindow(display, from);
    if (received) bytes = g_bytes_new_take(received, length);
  }
  length = 0;
  const uint8_t *data = bytes ? g_bytes_get_data(bytes, &length) : NULL;
  complete(request, data ? MX_CLIP_PNG : MX_CLIP_EMPTY, data, length);
  g_clear_pointer(&bytes, g_bytes_unref);
}
