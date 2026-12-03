#include "index.h"

#include <limits.h>
#include <stdlib.h>
#include <windowsx.h>

static const signed char physical[] = {
  [0x01] = MX_KEY_ESCAPE + 1, [0x02] = MX_KEY_1 + 1, [0x03] = MX_KEY_2 + 1,
  [0x04] = MX_KEY_3 + 1, [0x05] = MX_KEY_4 + 1, [0x06] = MX_KEY_5 + 1,
  [0x07] = MX_KEY_6 + 1, [0x08] = MX_KEY_7 + 1, [0x09] = MX_KEY_8 + 1,
  [0x0a] = MX_KEY_9 + 1, [0x0b] = MX_KEY_0 + 1, [0x0c] = MX_KEY_MINUS + 1,
  [0x0d] = MX_KEY_EQUAL + 1, [0x0e] = MX_KEY_BACKSPACE + 1, [0x0f] = MX_KEY_TAB + 1,
  [0x10] = MX_KEY_Q + 1, [0x11] = MX_KEY_W + 1, [0x12] = MX_KEY_E + 1,
  [0x13] = MX_KEY_R + 1, [0x14] = MX_KEY_T + 1, [0x15] = MX_KEY_Y + 1,
  [0x16] = MX_KEY_U + 1, [0x17] = MX_KEY_I + 1, [0x18] = MX_KEY_O + 1,
  [0x19] = MX_KEY_P + 1, [0x1a] = MX_KEY_LEFT_BRACKET + 1,
  [0x1b] = MX_KEY_RIGHT_BRACKET + 1, [0x1c] = MX_KEY_RETURN + 1,
  [0x1e] = MX_KEY_A + 1, [0x1f] = MX_KEY_S + 1, [0x20] = MX_KEY_D + 1,
  [0x21] = MX_KEY_F + 1, [0x22] = MX_KEY_G + 1, [0x23] = MX_KEY_H + 1,
  [0x24] = MX_KEY_J + 1, [0x25] = MX_KEY_K + 1, [0x26] = MX_KEY_L + 1,
  [0x27] = MX_KEY_SEMICOLON + 1, [0x28] = MX_KEY_QUOTE + 1, [0x29] = MX_KEY_GRAVE + 1,
  [0x2b] = MX_KEY_BACKSLASH + 1, [0x2c] = MX_KEY_Z + 1, [0x2d] = MX_KEY_X + 1,
  [0x2e] = MX_KEY_C + 1, [0x2f] = MX_KEY_V + 1, [0x30] = MX_KEY_B + 1,
  [0x31] = MX_KEY_N + 1, [0x32] = MX_KEY_M + 1, [0x33] = MX_KEY_COMMA + 1,
  [0x34] = MX_KEY_PERIOD + 1, [0x35] = MX_KEY_SLASH + 1, [0x39] = MX_KEY_SPACE + 1,
};

int mx_win_modifiers(void) {
  return (GetKeyState(VK_SHIFT) < 0 ? MX_SHIFT : 0) | (GetKeyState(VK_CONTROL) < 0 ? MX_CONTROL : 0)
    | (GetKeyState(VK_MENU) < 0 ? MX_ALT : 0)
    | ((GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) ? MX_COMMAND : 0);
}

int mx_win_keyboard_state(void) {
  return mx_win_modifiers() | ((GetKeyState(VK_CAPITAL) & 1) ? MX_CAPS_LOCK : 0);
}

static bool modifier_key(WPARAM key) {
  switch (key) {
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_MENU: case VK_LMENU: case VK_RMENU:
    case VK_LWIN: case VK_RWIN: case VK_CAPITAL: case VK_NUMLOCK: case VK_SCROLL:
      return true;
    default: return false;
  }
}

static int button(UINT message) {
  switch (message) {
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: return 1;
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: return 2;
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: return 3;
    default: return 0;
  }
}

static bool down(UINT message) {
  return message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN;
}

static int keycode(WPARAM key, LPARAM data) {
  static const int function[] = {MX_KEY_F1, MX_KEY_F2, MX_KEY_F3, MX_KEY_F4, MX_KEY_F5,
    MX_KEY_F6, MX_KEY_F7, MX_KEY_F8, MX_KEY_F9, MX_KEY_F10, MX_KEY_F11, MX_KEY_F12};
  if (key >= VK_F1 && key <= VK_F12) return function[key - VK_F1];
  switch (key) {
    case VK_UP: return MX_KEY_UP;
    case VK_DOWN: return MX_KEY_DOWN;
    case VK_LEFT: return MX_KEY_LEFT;
    case VK_RIGHT: return MX_KEY_RIGHT;
    case VK_HOME: return MX_KEY_HOME;
    case VK_END: return MX_KEY_END;
    case VK_PRIOR: return MX_KEY_PAGE_UP;
    case VK_NEXT: return MX_KEY_PAGE_DOWN;
    case VK_DELETE: return MX_KEY_DELETE;
    default: break;
  }
  unsigned scan = (data >> 16) & 255;
  return scan < sizeof(physical) ? physical[scan] - 1 : -1;
}

int mxp_key_equivalent(const char *layout_name, const char *key, int modifiers,
    char *matched, char *label, int capacity, int *match_modifiers) {
  (void)layout_name;
  if (!key || !*key || key[1] || capacity < 2 || !matched || !label || !match_modifiers) return 0;
  static const char base[] = "`1234567890-=[]\\;',./";
  static const char upper[] = "~!@#$%^&*()_+{}|:\"<>?";
  static const UINT codes[] = {
    VK_OEM_3, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0',
    VK_OEM_MINUS, VK_OEM_PLUS, VK_OEM_4, VK_OEM_6, VK_OEM_5,
    VK_OEM_1, VK_OEM_7, VK_OEM_COMMA, VK_OEM_PERIOD, VK_OEM_2,
  };
  const char *unshifted = strchr(base, key[0]);
  const char *shifted = strchr(upper, key[0]);
  if (!unshifted && !shifted) return 0;
  UINT vk = codes[unshifted ? unshifted - base : shifted - upper];
  HKL layout = GetKeyboardLayout(0);
  UINT scan = MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, layout);
  if (!scan) return 0;
  BYTE state[256] = {0};
  WCHAR characters[8];
  int count = ToUnicodeEx(vk, scan, state, characters, 8, 4, layout);
  // a negative count describes a dead key's printable label
  if (count < 0) count = -count;
  if (!count || characters[0] < 32 || characters[0] == 127) return 0;
  int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, characters, count,
    label, capacity - 1, NULL, NULL);
  if (!bytes) return 0;
  label[bytes] = 0;
  *match_modifiers = modifiers;
  if (shifted) *match_modifiers |= MX_SHIFT;
  if (*match_modifiers & MX_SHIFT) {
    state[VK_SHIFT] = 0x80;
    count = ToUnicodeEx(vk, scan, state, characters, 8, 4, layout);
    if (count < 0) count = -count;
    if (!count || characters[0] < 32 || characters[0] == 127) return 0;
  }
  bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, characters, count,
    matched, capacity - 1, NULL, NULL);
  if (!bytes) return 0;
  matched[bytes] = 0;
  return 1;
}

static bool key_event(MxWindow *w, WPARAM key, LPARAM data, bool released) {
  int code = keycode(key, data), modifiers = mx_win_modifiers();
  BYTE state[256];
  WCHAR letters[8];
  char *logical = NULL;
  if (GetKeyboardState(state)) {
    if ((modifiers & (MX_CONTROL | MX_ALT)) != (MX_CONTROL | MX_ALT)) {
      state[VK_CONTROL] = state[VK_LCONTROL] = state[VK_RCONTROL] = 0;
      state[VK_MENU] = state[VK_LMENU] = state[VK_RMENU] = 0;
    }
    // preserve the keyboard dead-key state for TranslateMessage
    int count = ToUnicodeEx((UINT)key, (data >> 16) & 255, state, letters, 8, 4, GetKeyboardLayout(0));
    if (count > 0 && letters[0] >= 32 && letters[0] != 127) logical = mx_win_utf8(letters, count);
  }
  bool repeat = !released && (data & (1L << 30)) != 0;
  int result = MX_KEY_UNHANDLED;
  if (!released || code >= 0 || logical)
    result = w->event(w->token, released ? MX_KEY_RELEASE : MX_KEY, 0, 0, repeat, 0, code, modifiers, logical);
  free(logical);
  return result != MX_KEY_UNHANDLED;
}

static void characters(MxWindow *w, const WCHAR *text, int length) {
  char *utf8 = mx_win_utf8(text, length);
  if (utf8 && *utf8) w->event(w->token, MX_TEXT, 0, 0, 0, 0, 0, 0, utf8);
  free(utf8);
}

static void character(MxWindow *w, WPARAM key) {
  if (key >= 0xd800 && key <= 0xdbff) {
    w->surrogate = (WCHAR)key;
    return;
  }
  WCHAR high = w->surrogate;
  w->surrogate = 0;
  if (key >= 0xdc00 && key <= 0xdfff) {
    WCHAR pair[] = {high, (WCHAR)key};
    if (high) characters(w, pair, 2);
  } else if (key >= 32 && key != 127) {
    WCHAR value = (WCHAR)key;
    characters(w, &value, 1);
  }
}

void mx_win_cursor(MxWindow *w) {
  static const LPCWSTR names[MX_CURSOR_COUNT] = {
    [MX_CURSOR_ARROW] = IDC_ARROW, [MX_CURSOR_POINTER] = IDC_HAND,
    [MX_CURSOR_TEXT] = IDC_IBEAM, [MX_CURSOR_CROSSHAIR] = IDC_CROSS,
    [MX_CURSOR_OPEN_HAND] = IDC_HAND, [MX_CURSOR_CLOSED_HAND] = IDC_SIZEALL,
    [MX_CURSOR_W] = IDC_SIZEWE, [MX_CURSOR_E] = IDC_SIZEWE, [MX_CURSOR_EW] = IDC_SIZEWE,
    [MX_CURSOR_N] = IDC_SIZENS, [MX_CURSOR_S] = IDC_SIZENS, [MX_CURSOR_NS] = IDC_SIZENS,
    [MX_CURSOR_NWSE] = IDC_SIZENWSE, [MX_CURSOR_NESW] = IDC_SIZENESW,
    [MX_CURSOR_COLUMN] = IDC_SIZEWE, [MX_CURSOR_ROW] = IDC_SIZENS,
    [MX_CURSOR_VERTICAL_TEXT] = IDC_IBEAM, [MX_CURSOR_FORBIDDEN] = IDC_NO,
    [MX_CURSOR_LINK] = IDC_HAND, [MX_CURSOR_COPY] = IDC_ARROW, [MX_CURSOR_MENU] = IDC_ARROW,
  };
  SetCursor(w->cursor == MX_CURSOR_HIDDEN ? NULL : LoadCursorW(NULL, names[w->cursor]));
}

static void motion(MxWindow *w, LPARAM data) {
  float x = GET_X_LPARAM(data) / w->scale, y = GET_Y_LPARAM(data) / w->scale;
  float dx = w->inside ? x - w->x : 0, dy = w->inside ? y - w->y : 0;
  if (!w->inside) {
    TRACKMOUSEEVENT tracking = {sizeof(tracking), TME_LEAVE, w->hwnd, 0};
    TrackMouseEvent(&tracking);
    w->inside = true;
  }
  w->x = x;
  w->y = y;
  w->event(w->token, MX_MOVE, x, y, dx, dy, w->dragging ? 1 : 0, mx_win_modifiers(), NULL);
}

static void pointer_button(MxWindow *w, UINT kind, LPARAM data, int key) {
  bool pressed = down(kind);
  float x = GET_X_LPARAM(data) / w->scale, y = GET_Y_LPARAM(data) / w->scale;
  if (key == 1) {
    w->dragging = pressed;
    if (pressed) SetCapture(w->hwnd);
  }
  w->event(w->token, pressed ? MX_DOWN : MX_UP, x, y, 0, 0, key, mx_win_modifiers(), NULL);
  if (!pressed && key == 1 && GetCapture() == w->hwnd) ReleaseCapture();
}

static void wheel(MxWindow *w, UINT kind, WPARAM key, LPARAM data) {
  POINT point = {GET_X_LPARAM(data), GET_Y_LPARAM(data)};
  ScreenToClient(w->hwnd, &point);
  float change = GET_WHEEL_DELTA_WPARAM(key) * 40.0f / WHEEL_DELTA;
  w->event(w->token, MX_SCROLL, point.x / w->scale, point.y / w->scale,
    kind == WM_MOUSEHWHEEL ? -change : 0, kind == WM_MOUSEWHEEL ? change : 0,
    0, mx_win_modifiers(), NULL);
}

LRESULT mx_win_input(MxWindow *w, UINT kind, WPARAM key, LPARAM data, bool *handled) {
  *handled = true;
  if ((kind == WM_KEYDOWN || kind == WM_KEYUP || kind == WM_SYSKEYDOWN || kind == WM_SYSKEYUP) &&
      modifier_key(key)) {
    w->event(w->token, MX_MODIFIERS_CHANGED, 0, 0, 0, 0, 0, mx_win_keyboard_state(), NULL);
    *handled = w->closing;
    return 0;
  }
  switch (kind) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
      w->translate = key == VK_PROCESSKEY || w->composing || !key_event(w, key, data, false);
      *handled = !w->translate;
      break;
    case WM_KEYUP:
    case WM_SYSKEYUP:
      *handled = key != VK_PROCESSKEY && !w->composing && key_event(w, key, data, true);
      break;
    case WM_CHAR:
      if (!w->composing) character(w, key);
      break;
    case WM_IME_CHAR:
      if (mx_win_ime_current(w)) character(w, key);
      break;
    case WM_UNICHAR:
      if (key == UNICODE_NOCHAR) return TRUE;
      if (w->composing) break;
      if (key <= 0xffff) character(w, key);
      else if (key <= 0x10ffff) {
        WCHAR pair[] = {(WCHAR)(0xd800 + ((key - 0x10000) >> 10)),
          (WCHAR)(0xdc00 + ((key - 0x10000) & 1023))};
        characters(w, pair, 2);
      }
      break;
    case WM_MOUSEMOVE:
      motion(w, data);
      break;
    case WM_MOUSELEAVE:
      w->inside = false;
      w->event(w->token, MX_LEAVE, w->x, w->y, 0, 0, 0, mx_win_modifiers(), NULL);
      break;
    case WM_CAPTURECHANGED:
      w->dragging = false;
      break;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
      wheel(w, kind, key, data);
      break;
    default: {
      int clicked = button(kind);
      if (clicked) pointer_button(w, kind, data, clicked);
      else *handled = false;
    }
  }
  return 0;
}
