#ifndef MOXY_UI_X11_H
#define MOXY_UI_X11_H

#include "../window.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>

enum {
  Utf8, Clipboard, Targets, Text, CompoundText, Incr, Transfer, NetName, NetActive, NetSupported,
  WmProtocols, WmDelete, DndAware, DndEnter, DndPosition, DndStatus, DndLeave, DndDrop, DndFinished,
  DndSelection, DndTypeList, DndCopy, UriList, PlainUtf8, Plain, DndProxy, Timestamp, DndPrivate,
  FrameExtents, NetSupportedHints, NetState, NetMaxHorizontal, NetMaxVertical, NetFullscreen,
  Png, NetUserTime, NetMoveResize, MotifHints, NetStacking, AtomCount,
};

typedef struct {
  Window id;
  Colormap colormap;
  XIC input;
  GString *preedit;
  int width, height;
  int mode_after_fullscreen;
  int pointer_x, pointer_y;
  int cursor, chrome_mode;
  Cursor applied_cursor;
  bool pointer_inside;
  bool shown, obscured, focused, ime, initial_focus_hint, fixed_size;
  bool client_titlebar, chrome_maximize;
  bool keys[256];
  Window drag_source;
  Atom drag_file, drag_text;
  int drag_version, drag_accept;
  float drag_x, drag_y;
} MxXWindow;

typedef struct {
  Display *display;
  Window root;
  Window clipboard_window;
  Atom manager;
  Atom compositor;
  Atom atoms[AtomCount];
  XContext windows;
  XIM im;
  XIMStyle im_style;
  int screen;
  int keyboard_token, xkb_event;
  float scale;
  unsigned alt, command;
  bool deactivate_repeat, keyboard_layout_dirty;
  Cursor cursors[MX_CURSOR_COUNT];
  int keys[256];
  char *clipboard, *paste;
  GBytes *clipboard_png;
  const XMotionEvent *motion;
  const XButtonEvent *press;
} MxXServer;

extern MxXServer mx_x11;

static inline MxXWindow *mx_x11_window(MxWindow *window) { return window->handle; }

void mx_x11_keys(void);
void mx_x11_watch_modifiers(void);
void mx_x11_keyboard_layout(void);
int mx_x11_keyboard_state(void);
bool mx_x11_keyboard_event(XEvent *event);
void mx_x11_displays_open(void);
void mx_x11_displays_close(void);
bool mx_x11_display_event(XEvent *event);
void mx_x11_displays(void *context, MxDisplayEmit emit);
uint64_t mx_x11_window_display(MxWindow *window);
MxDisplayRect mx_x11_work_area(uint64_t display_id);
int mx_x11_window_mode(MxWindow *window);
bool mx_x11_mode_supported(MxWindow *window, int mode);
bool mx_x11_set_mode(MxWindow *window, int mode);
void mx_x11_initial_mode(MxWindow *window, int mode);
void mx_x11_mode_changed(MxWindow *window);
void mx_x11_im_open(void);
void mx_x11_ic_open(MxWindow *window);
void mx_x11_ic_focus(MxWindow *window, bool focused);
void mx_x11_key(MxWindow *window, XKeyEvent *event);
int mx_x11_modifiers(unsigned state);
void mx_x11_ime_enable(MxWindow *window, int active);
void mx_x11_ime_anchor(MxWindow *window, float x, float y, float height, const char *text,
                       long start, long end);

void mx_x11_clipboard_write(const char *text);
const char *mx_x11_clipboard_read(void);
void mx_x11_image_clipboard(int request, const uint8_t *png, size_t length,
                            MxClipboardResult complete);
void mx_x11_selection_request(XSelectionRequestEvent *event);
void mx_x11_selection_lost(XSelectionClearEvent *event);
char *mx_x11_selection(Window window, Atom selection, Atom target, Time time);
void mx_x11_property_text(Window window, Atom property, Atom type, const unsigned char *text,
                         size_t length);

void mx_x11_drag_offer(MxWindow *window);
bool mx_x11_drag_event(MxWindow *window, XClientMessageEvent *event);
bool mx_x11_drag_export(MxWindow *window, const char *text, const char *file);
bool mx_x11_drag_source_event(XEvent *event);
bool mx_x11_drag_selection(const XSelectionRequestEvent *request, Atom property);
void mx_x11_drag_lost(const XSelectionClearEvent *event);
void mx_x11_drag_closed(int token);
int mx_x11_drag_timeout(int timeout);

#endif
