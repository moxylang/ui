#include "index.h"

#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <string.h>
#include <wchar.h>
#include <xkbcommon/xkbcommon.h>

static int physical(const char name[4]) {
  const int top[] = {
    MX_KEY_Q, MX_KEY_W, MX_KEY_E, MX_KEY_R, MX_KEY_T, MX_KEY_Y, MX_KEY_U, MX_KEY_I, MX_KEY_O,
    MX_KEY_P, MX_KEY_LEFT_BRACKET, MX_KEY_RIGHT_BRACKET,
  };
  const int middle[] = {
    MX_KEY_A, MX_KEY_S, MX_KEY_D, MX_KEY_F, MX_KEY_G, MX_KEY_H, MX_KEY_J, MX_KEY_K, MX_KEY_L,
    MX_KEY_SEMICOLON, MX_KEY_QUOTE,
  };
  const int bottom[] = {
    MX_KEY_Z, MX_KEY_X, MX_KEY_C, MX_KEY_V, MX_KEY_B, MX_KEY_N, MX_KEY_M, MX_KEY_COMMA,
    MX_KEY_PERIOD, MX_KEY_SLASH,
  };
  const int numeric[] = {
    MX_KEY_1, MX_KEY_2, MX_KEY_3, MX_KEY_4, MX_KEY_5, MX_KEY_6, MX_KEY_7, MX_KEY_8, MX_KEY_9,
    MX_KEY_0, MX_KEY_MINUS, MX_KEY_EQUAL,
  };
  if (name[2] < '0' || name[2] > '9' || name[3] < '0' || name[3] > '9') return -1;
  int row = (name[2] - '0') * 10 + name[3] - '0' - 1;
  if (name[0] != 'A' || row < 0) return -1;
  switch (name[1]) {
    case 'D': return row < (int)G_N_ELEMENTS(top) ? top[row] : -1;
    case 'C': return row < (int)G_N_ELEMENTS(middle) ? middle[row] : -1;
    case 'B': return row < (int)G_N_ELEMENTS(bottom) ? bottom[row] : -1;
    case 'E': return row < (int)G_N_ELEMENTS(numeric) ? numeric[row] : -1;
    default: return -1;
  }
}

static int special(KeySym sym, KeyCode fallback) {
  const int functions[] = {
    MX_KEY_F1, MX_KEY_F2, MX_KEY_F3, MX_KEY_F4, MX_KEY_F5, MX_KEY_F6, MX_KEY_F7, MX_KEY_F8,
    MX_KEY_F9, MX_KEY_F10, MX_KEY_F11, MX_KEY_F12,
  };
  if (sym >= XK_F1 && sym <= XK_F12) return functions[sym - XK_F1];
  switch (sym) {
    case XK_grave: return MX_KEY_GRAVE;
    case XK_backslash: return MX_KEY_BACKSLASH;
    case XK_Return:
    case XK_KP_Enter: return MX_KEY_RETURN;
    case XK_Tab:
    case XK_ISO_Left_Tab: return MX_KEY_TAB;
    case XK_space: return MX_KEY_SPACE;
    case XK_BackSpace: return MX_KEY_BACKSPACE;
    case XK_Escape: return MX_KEY_ESCAPE;
    case XK_Home:
    case XK_KP_Home: return MX_KEY_HOME;
    case XK_Delete:
    case XK_KP_Delete: return MX_KEY_DELETE;
    case XK_End:
    case XK_KP_End: return MX_KEY_END;
    case XK_Page_Up:
    case XK_KP_Page_Up: return MX_KEY_PAGE_UP;
    case XK_Page_Down:
    case XK_KP_Page_Down: return MX_KEY_PAGE_DOWN;
    case XK_Left:
    case XK_KP_Left: return MX_KEY_LEFT;
    case XK_Right:
    case XK_KP_Right: return MX_KEY_RIGHT;
    case XK_Down:
    case XK_KP_Down: return MX_KEY_DOWN;
    case XK_Up:
    case XK_KP_Up: return MX_KEY_UP;
    default: return 256 + fallback;
  }
}

void mx_x11_keys(void) {
  Display *display = mx_x11.display;
  Bool supported = False;
  XkbSetDetectableAutoRepeat(display, True, &supported);
  mx_x11.deactivate_repeat = !supported;
  int first, last;
  XDisplayKeycodes(display, &first, &last);
  XkbDescPtr keyboard = XkbGetKeyboard(display, XkbAllComponentsMask, XkbUseCoreKbd);
  for (int key = first; key <= last; key++) {
    int name = keyboard && keyboard->names && keyboard->names->keys
      ? physical(keyboard->names->keys[key].name) : -1;
    mx_x11.keys[key] = name < 0 ? special(XkbKeycodeToKeysym(display, key, 0, 0), key) : name;
  }
  if (keyboard) XkbFreeKeyboard(keyboard, XkbAllComponentsMask, True);

  XModifierKeymap *mods = XGetModifierMapping(display);
  mx_x11.alt = 0;
  mx_x11.command = 0;
  if (!mods) return;
  for (int i = 0; i < 8; i++) {
    for (int k = 0; k < mods->max_keypermod; k++) {
      KeyCode key = mods->modifiermap[i * mods->max_keypermod + k];
      KeySym sym = key ? XkbKeycodeToKeysym(display, key, 0, 0) : NoSymbol;
      if (sym == XK_Alt_L || sym == XK_Alt_R || sym == XK_Meta_L || sym == XK_Meta_R) {
        mx_x11.alt |= 1u << i;
      }
      if (sym == XK_Super_L || sym == XK_Super_R || sym == XK_Hyper_L || sym == XK_Hyper_R) {
        mx_x11.command |= 1u << i;
      }
    }
  }
  XFreeModifiermap(mods);
}

int mx_x11_modifiers(unsigned state) {
  return ((state & ShiftMask) ? MX_SHIFT : 0) | ((state & ControlMask) ? MX_CONTROL : 0) |
    ((state & mx_x11.alt) ? MX_ALT : 0) | ((state & mx_x11.command) ? MX_COMMAND : 0);
}

static int keyboard_flags(unsigned state, unsigned locked) {
  return mx_x11_modifiers(state) | ((locked & LockMask) ? MX_CAPS_LOCK : 0);
}

void mx_x11_watch_modifiers(void) {
  int opcode, event, error, major = XkbMajorVersion, minor = XkbMinorVersion;
  Display *display = mx_x11.display;
  if (!XkbQueryExtension(display, &opcode, &event, &error, &major, &minor)) return;
  unsigned state = XkbModifierStateMask | XkbModifierLockMask | XkbGroupStateMask;
  if (!XkbSelectEventDetails(display, XkbUseCoreKbd, XkbStateNotify, state, state)) return;
  unsigned mapping = XkbNewKeyboardNotifyMask | XkbMapNotifyMask;
  XkbSelectEvents(display, XkbUseCoreKbd, mapping, mapping);
  XkbSelectEventDetails(display, XkbUseCoreKbd, XkbNamesNotify, XkbGroupNamesMask, XkbGroupNamesMask);
  mx_x11.xkb_event = event;
}

void mx_x11_keyboard_layout(void) {
  mx_x11.keyboard_layout_dirty = false;
  Display *display = mx_x11.display;
  XkbStateRec state;
  char *name = NULL;
  if (mx_x11.xkb_event && XkbGetState(display, XkbUseCoreKbd, &state) == Success &&
      state.group < XkbNumKbdGroups) {
    XkbDescPtr map = XkbAllocKeyboard();
    if (map) {
      map->device_spec = XkbUseCoreKbd;
      if (XkbGetNames(display, XkbGroupNamesMask, map) == Success && map->names) {
        Atom group = map->names->groups[state.group];
        if (group != None) name = XGetAtomName(display, group);
      }
      XkbFreeKeyboard(map, XkbNamesMask, True);
    }
  }
  mx_keyboard_layout(name);
  if (name) XFree(name);
}

int mx_x11_keyboard_state(void) {
  XkbStateRec state;
  if (!mx_x11.xkb_event || XkbGetState(mx_x11.display, XkbUseCoreKbd, &state) != Success) return -1;
  return keyboard_flags(state.mods, state.locked_mods);
}

bool mx_x11_keyboard_event(XEvent *event) {
  if (!mx_x11.xkb_event || event->type != mx_x11.xkb_event) return false;
  XkbEvent *xkb = (XkbEvent *)event;
  switch (xkb->any.xkb_type) {
    case XkbStateNotify: {
      if (xkb->state.changed & XkbGroupStateMask) mx_x11.keyboard_layout_dirty = true;
      MxWindow *window = mx_find_window(mx_x11.keyboard_token);
      if (window) window->event(window->token, MX_MODIFIERS_CHANGED, 0, 0, 0, 0, 0,
        keyboard_flags(xkb->state.mods, xkb->state.locked_mods), NULL);
      break;
    }
    case XkbMapNotify:
      XkbRefreshKeyboardMapping(&xkb->map);
      mx_x11_keys();
      mx_x11.keyboard_layout_dirty = true;
      break;
    case XkbNewKeyboardNotify:
      mx_x11_keys();
      mx_x11.keyboard_layout_dirty = true;
      break;
    case XkbNamesNotify:
      mx_x11.keyboard_layout_dirty = true;
      break;
  }
  return true;
}

static void mark(MxWindow *w, const char *text, int from, int to) {
  w->composing = text && *text;
  if (!w->closing) w->event(w->token, MX_MARK, 0, 0, 0, 0, from, to, text);
}

static int preedit_start(XIM input, XPointer client, XPointer data) {
  (void)input;
  (void)data;
  MxWindow *window = (MxWindow *)client;
  g_string_truncate(mx_x11_window(window)->preedit, 0);
  return -1;
}

static void preedit_done(XIM input, XPointer client, XPointer data) {
  (void)input;
  (void)data;
  MxWindow *window = (MxWindow *)client;
  g_string_truncate(mx_x11_window(window)->preedit, 0);
  if (window->composing) mark(window, "", -1, -1);
}

static int byte_at(GString *value, int index) {
  glong length = g_utf8_strlen(value->str, value->len);
  return (int)(g_utf8_offset_to_pointer(value->str, CLAMP(index, 0, length)) - value->str);
}

static char *preedit_text(XIMText *text) {
  if (!text || !text->length) return NULL;
  if (text->encoding_is_wchar) {
    if (!text->string.wide_char) return NULL;
    return g_convert((const char *)text->string.wide_char, text->length * sizeof(wchar_t),
      "UTF-8", "WCHAR_T", NULL, NULL, NULL);
  }
  if (!text->string.multi_byte) return NULL;
  return g_locale_to_utf8(text->string.multi_byte, -1, NULL, NULL, NULL);
}

static void preedit_draw(XIM input, XPointer client, XPointer data) {
  (void)input;
  MxWindow *window = (MxWindow *)client;
  MxXWindow *x = mx_x11_window(window);
  XIMPreeditDrawCallbackStruct *event = (void *)data;
  int from = byte_at(x->preedit, event->chg_first);
  int to = byte_at(x->preedit, event->chg_first + event->chg_length);
  g_string_erase(x->preedit, from, MAX(0, to - from));
  char *value = preedit_text(event->text);
  if (value) {
    g_string_insert(x->preedit, from, value);
    g_free(value);
  }
  from = to = byte_at(x->preedit, event->caret);
  if (event->text && event->text->feedback) {
    for (int i = 0; i < event->text->length; i++) {
      if (!(event->text->feedback[i] & XIMReverse)) continue;
      int first = i;
      while (i + 1 < event->text->length && (event->text->feedback[i + 1] & XIMReverse)) i++;
      from = byte_at(x->preedit, event->chg_first + first);
      to = byte_at(x->preedit, event->chg_first + i + 1);
      break;
    }
  }
  mark(window, x->preedit->str, from, to);
}

static void preedit_caret(XIM input, XPointer client, XPointer data) {
  (void)input;
  MxWindow *window = (MxWindow *)client;
  XIMPreeditCaretCallbackStruct *event = (void *)data;
  GString *value = mx_x11_window(window)->preedit;
  int at = byte_at(value, event->position);
  mark(window, value->str, at, at);
}

void mx_x11_im_open(void) {
  setlocale(LC_CTYPE, "");
  XSetLocaleModifiers("");
  mx_x11.im = XOpenIM(mx_x11.display, NULL, NULL, NULL);
  if (!mx_x11.im) {
    XSetLocaleModifiers("@im=none");
    mx_x11.im = XOpenIM(mx_x11.display, NULL, NULL, NULL);
  }
  if (!mx_x11.im) return;
  XIMStyles *styles = NULL;
  if (XGetIMValues(mx_x11.im, XNQueryInputStyle, &styles, NULL) || !styles) return;
  const XIMStyle preference[] = {
    XIMPreeditCallbacks | XIMStatusNothing, XIMPreeditPosition | XIMStatusNothing,
    XIMPreeditNothing | XIMStatusNothing, XIMPreeditNone | XIMStatusNone,
  };
  for (unsigned i = 0; i < G_N_ELEMENTS(preference) && !mx_x11.im_style; i++)
    for (unsigned k = 0; k < styles->count_styles; k++)
      if (styles->supported_styles[k] == preference[i]) mx_x11.im_style = preference[i];
  XFree(styles);
}

void mx_x11_ic_open(MxWindow *window) {
  if (!mx_x11.im || !mx_x11.im_style) return;
  MxXWindow *x = mx_x11_window(window);
  XIMStyle style = mx_x11.im_style;
  XVaNestedList preedit = NULL;
  if (style & XIMPreeditCallbacks) {
    x->preedit = g_string_new(NULL);
    // the protocol's start callback returns the maximum preedit length.
    union { XIMProc callback; int (*start)(XIM, XPointer, XPointer); } begin = {.start = preedit_start};
    XIMCallback start = {(XPointer)window, begin.callback};
    XIMCallback done = {(XPointer)window, preedit_done};
    XIMCallback draw = {(XPointer)window, preedit_draw};
    XIMCallback caret = {(XPointer)window, preedit_caret};
    preedit = XVaCreateNestedList(0, XNPreeditStartCallback, &start, XNPreeditDrawCallback, &draw,
      XNPreeditCaretCallback, &caret, XNPreeditDoneCallback, &done, NULL);
  } else if (style & XIMPreeditPosition) {
    XPoint spot = {0, 0};
    preedit = XVaCreateNestedList(0, XNSpotLocation, &spot, NULL);
  }

  if (preedit) {
    x->input = XCreateIC(mx_x11.im, XNInputStyle, style, XNClientWindow, x->id,
      XNFocusWindow, x->id, XNPreeditAttributes, preedit, NULL);
    XFree(preedit);
  } else {
    x->input = XCreateIC(mx_x11.im, XNInputStyle, style, XNClientWindow, x->id,
      XNFocusWindow, x->id, NULL);
  }
  if (x->input) {
    long filter = 0;
    if (!XGetICValues(x->input, XNFilterEvents, &filter, NULL) && filter) {
      XWindowAttributes attributes;
      if (XGetWindowAttributes(mx_x11.display, x->id, &attributes))
        XSelectInput(mx_x11.display, x->id, attributes.your_event_mask | filter);
    }
  }
}

static void reset(MxWindow *window) {
  MxXWindow *x = mx_x11_window(window);
  if (x->input) {
    char *text = Xutf8ResetIC(x->input);
    if (text) XFree(text);
  }
  if (x->preedit) g_string_truncate(x->preedit, 0);
  if (window->composing) mark(window, "", -1, -1);
}

void mx_x11_ic_focus(MxWindow *window, bool focused) {
  MxXWindow *x = mx_x11_window(window);
  if (x->input && x->ime && focused) XSetICFocus(x->input);
  else if (x->input && !focused) {
    XUnsetICFocus(x->input);
    reset(window);
  }
}

void mx_x11_ime_enable(MxWindow *window, int active) {
  MxXWindow *x = mx_x11_window(window);
  if (window->composing) reset(window);
  if (x->ime == (active != 0)) return;
  x->ime = active != 0;
  if (!x->input) return;
  if (x->ime && x->focused) XSetICFocus(x->input);
  else XUnsetICFocus(x->input);
}

void mx_x11_ime_anchor(MxWindow *window, float x, float y, float height, const char *text,
                       long start, long end) {
  (void)text; (void)start; (void)end;
  XIC input = mx_x11_window(window)->input;
  if (!input || !(mx_x11.im_style & XIMPreeditPosition)) return;
  float scale = mx_x11.scale;
  XPoint spot = { .x = (short)CLAMP(roundf(x * scale), SHRT_MIN, SHRT_MAX),
    .y = (short)CLAMP(roundf((y + height) * scale), SHRT_MIN, SHRT_MAX) };
  XVaNestedList change = XVaCreateNestedList(0, XNSpotLocation, &spot, NULL);
  if (change) {
    XSetICValues(input, XNPreeditAttributes, change, NULL);
    XFree(change);
  }
}

static int lookup_text(XKeyEvent *e, XIC input, char **buffer, char local[64], KeySym sym) {
  *buffer = local;
  if (input) {
    Status status;
    KeySym translated;
    int count = Xutf8LookupString(input, e, local, 63, &translated, &status);
    if (status == XBufferOverflow && count > 0) {
      *buffer = g_malloc((size_t)count + 1);
      count = Xutf8LookupString(input, e, *buffer, count, &translated, &status);
    }
    return (status == XLookupChars || status == XLookupBoth) ? count : 0;
  }
  gunichar ch = xkb_keysym_to_utf32(sym);
  return ch ? g_unichar_to_utf8(ch, local) : 0;
}

void mx_x11_key(MxWindow *window, XKeyEvent *e) {
  MxXWindow *x = mx_x11_window(window);
  if (e->keycode >= 256) return;
  unsigned key = e->keycode;
  bool released = e->type == KeyRelease;
  if (released) {
    if (mx_x11.deactivate_repeat && XPending(mx_x11.display)) {
      XEvent next;
      XPeekEvent(mx_x11.display, &next);
      if (next.type == KeyPress && next.xkey.window == e->window &&
          next.xkey.keycode == key && next.xkey.time == e->time) return;
    }
  }
  // XIM can return a synthetic key event with a commit and no physical keycode.
  bool repeat = !released && key && x->keys[key];
  if (key) x->keys[key] = !released;
  int mods = mx_x11_modifiers(e->state);
  KeySym sym = NoSymbol;
  unsigned consumed = 0;
  XkbLookupKeySym(mx_x11.display, key, e->state & ~(ControlMask | mx_x11.alt | mx_x11.command),
    &consumed, &sym);
  if (IsModifierKey(sym)) return;

  char name[8] = {0};
  gunichar ch = xkb_keysym_to_utf32(sym);
  const char *logical = XKeysymToString(sym);
  if (ch && !g_unichar_iscntrl(ch) && ch != ' ') {
    g_unichar_to_utf8(ch, name);
    logical = name;
  }
  if (released) {
    if (key) window->event(window->token, MX_KEY_RELEASE, 0, 0, 0, 0, mx_x11.keys[key], mods, logical);
    return;
  }
  char local[64], *text = local;
  bool composing = window->composing;
  int count = x->ime ? lookup_text(e, x->input, &text, local, sym) : 0;
  int handled = key ? window->event(window->token, MX_KEY, 0, 0, repeat, 0,
    mx_x11.keys[key], mods, logical) : MX_KEY_UNHANDLED;
  if (!window->closing && x->ime && count > 0 &&
      (handled != MX_KEY_HANDLED || composing) && (!key || !(mods & (MX_CONTROL | MX_COMMAND | MX_ALT)))) {
    text[count] = 0;
    if (g_utf8_validate(text, count, NULL) && !g_unichar_iscntrl(g_utf8_get_char(text))) {
      window->composing = false;
      window->event(window->token, MX_TEXT, 0, 0, 0, 0, 0, 0, text);
    }
  }
  if (text != local) g_free(text);
}
