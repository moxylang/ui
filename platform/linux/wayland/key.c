#include "index.h"

#include <linux/input-event-codes.h>
#include <locale.h>
#include <math.h>
#include <sys/mman.h>
#include <unistd.h>

int mx_wl_modifiers(void) {
  struct xkb_state *state = mx_wl.keys;
  if (!state) return 0;
  return (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE) > 0 ? MX_SHIFT : 0) |
    (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0 ? MX_CONTROL : 0) |
    (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_ALT, XKB_STATE_MODS_EFFECTIVE) > 0 ? MX_ALT : 0) |
    (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_LOGO, XKB_STATE_MODS_EFFECTIVE) > 0 ? MX_COMMAND : 0);
}

void mx_wl_keyboard_layout(void) {
  const char *name = NULL;
  if (mx_wl.keys) {
    xkb_layout_index_t group = xkb_state_serialize_layout(mx_wl.keys, XKB_STATE_LAYOUT_EFFECTIVE);
    if (group != XKB_LAYOUT_INVALID) name = xkb_keymap_layout_get_name(mx_wl.keymap, group);
  }
  mx_keyboard_layout(name);
}

static int physical(uint32_t key) {
  static const int codes[] = {
    [KEY_A] = MX_KEY_A + 1, [KEY_B] = MX_KEY_B + 1, [KEY_C] = MX_KEY_C + 1,
    [KEY_D] = MX_KEY_D + 1, [KEY_E] = MX_KEY_E + 1, [KEY_F] = MX_KEY_F + 1,
    [KEY_G] = MX_KEY_G + 1, [KEY_H] = MX_KEY_H + 1, [KEY_I] = MX_KEY_I + 1,
    [KEY_J] = MX_KEY_J + 1, [KEY_K] = MX_KEY_K + 1, [KEY_L] = MX_KEY_L + 1,
    [KEY_M] = MX_KEY_M + 1, [KEY_N] = MX_KEY_N + 1, [KEY_O] = MX_KEY_O + 1,
    [KEY_P] = MX_KEY_P + 1, [KEY_Q] = MX_KEY_Q + 1, [KEY_R] = MX_KEY_R + 1,
    [KEY_S] = MX_KEY_S + 1, [KEY_T] = MX_KEY_T + 1, [KEY_U] = MX_KEY_U + 1,
    [KEY_V] = MX_KEY_V + 1, [KEY_W] = MX_KEY_W + 1, [KEY_X] = MX_KEY_X + 1,
    [KEY_Y] = MX_KEY_Y + 1, [KEY_Z] = MX_KEY_Z + 1,
    [KEY_1] = MX_KEY_1 + 1, [KEY_2] = MX_KEY_2 + 1, [KEY_3] = MX_KEY_3 + 1,
    [KEY_4] = MX_KEY_4 + 1, [KEY_5] = MX_KEY_5 + 1, [KEY_6] = MX_KEY_6 + 1,
    [KEY_7] = MX_KEY_7 + 1, [KEY_8] = MX_KEY_8 + 1, [KEY_9] = MX_KEY_9 + 1, [KEY_0] = MX_KEY_0 + 1,
    [KEY_F1] = MX_KEY_F1 + 1, [KEY_F2] = MX_KEY_F2 + 1, [KEY_F3] = MX_KEY_F3 + 1,
    [KEY_F4] = MX_KEY_F4 + 1, [KEY_F5] = MX_KEY_F5 + 1, [KEY_F6] = MX_KEY_F6 + 1,
    [KEY_F7] = MX_KEY_F7 + 1, [KEY_F8] = MX_KEY_F8 + 1, [KEY_F9] = MX_KEY_F9 + 1,
    [KEY_F10] = MX_KEY_F10 + 1, [KEY_F11] = MX_KEY_F11 + 1, [KEY_F12] = MX_KEY_F12 + 1,
    [KEY_EQUAL] = MX_KEY_EQUAL + 1, [KEY_MINUS] = MX_KEY_MINUS + 1,
    [KEY_LEFTBRACE] = MX_KEY_LEFT_BRACKET + 1, [KEY_RIGHTBRACE] = MX_KEY_RIGHT_BRACKET + 1,
    [KEY_APOSTROPHE] = MX_KEY_QUOTE + 1, [KEY_SEMICOLON] = MX_KEY_SEMICOLON + 1,
    [KEY_BACKSLASH] = MX_KEY_BACKSLASH + 1, [KEY_COMMA] = MX_KEY_COMMA + 1,
    [KEY_SLASH] = MX_KEY_SLASH + 1, [KEY_DOT] = MX_KEY_PERIOD + 1, [KEY_GRAVE] = MX_KEY_GRAVE + 1,
    [KEY_ENTER] = MX_KEY_RETURN + 1, [KEY_KPENTER] = MX_KEY_RETURN + 1, [KEY_TAB] = MX_KEY_TAB + 1,
    [KEY_SPACE] = MX_KEY_SPACE + 1, [KEY_BACKSPACE] = MX_KEY_BACKSPACE + 1,
    [KEY_ESC] = MX_KEY_ESCAPE + 1, [KEY_HOME] = MX_KEY_HOME + 1, [KEY_DELETE] = MX_KEY_DELETE + 1,
    [KEY_END] = MX_KEY_END + 1, [KEY_PAGEUP] = MX_KEY_PAGE_UP + 1,
    [KEY_PAGEDOWN] = MX_KEY_PAGE_DOWN + 1, [KEY_LEFT] = MX_KEY_LEFT + 1,
    [KEY_RIGHT] = MX_KEY_RIGHT + 1, [KEY_DOWN] = MX_KEY_DOWN + 1, [KEY_UP] = MX_KEY_UP + 1,
  };
  return key < G_N_ELEMENTS(codes) && codes[key] ? codes[key] - 1 : 256 + (int)key;
}

static bool modifier_key(uint32_t key) {
  switch (key) {
    case KEY_LEFTSHIFT: case KEY_RIGHTSHIFT: case KEY_LEFTCTRL: case KEY_RIGHTCTRL:
    case KEY_LEFTALT: case KEY_RIGHTALT: case KEY_LEFTMETA: case KEY_RIGHTMETA:
    case KEY_CAPSLOCK: case KEY_NUMLOCK: case KEY_SCROLLLOCK:
      return true;
    default: return false;
  }
}

static void key_event(MxWindow *window, uint32_t key, int kind, bool repeat) {
  if (!window || window->closing || !mx_wl.keys || modifier_key(key)) return;
  xkb_keycode_t code = key + 8;
  xkb_keysym_t sym = xkb_state_key_get_one_sym(mx_wl.keys, code);
  int mods = mx_wl_modifiers();
  char name[96] = {0};
  gunichar unicode = xkb_keysym_to_utf32(sym);
  if (unicode && !g_unichar_iscntrl(unicode) && unicode != ' ')
    g_unichar_to_utf8(unicode, name);
  else xkb_keysym_get_name(sym, name, sizeof(name));
  int answer = window->event(window->token, kind, 0, 0, repeat, 0, physical(key), mods, name);
  if (kind == MX_KEY_RELEASE || window->closing || !mx_wl_window(window)->editable ||
      answer == MX_KEY_HANDLED || (mods & (MX_CONTROL | MX_COMMAND | MX_ALT))) return;

  char text[64];
  int length = 0;
  if (mx_wl.compose) {
    xkb_compose_state_feed(mx_wl.compose, sym);
    switch (xkb_compose_state_get_status(mx_wl.compose)) {
      case XKB_COMPOSE_COMPOSING: return;
      case XKB_COMPOSE_COMPOSED:
        length = xkb_compose_state_get_utf8(mx_wl.compose, text, sizeof(text));
        xkb_compose_state_reset(mx_wl.compose);
        break;
      case XKB_COMPOSE_CANCELLED: xkb_compose_state_reset(mx_wl.compose); return;
      default: break;
    }
  }
  if (!length) length = xkb_state_key_get_utf8(mx_wl.keys, code, text, sizeof(text));
  if (length > 0 && length < (int)sizeof(text) && !g_unichar_iscntrl(g_utf8_get_char(text)))
    window->event(window->token, MX_TEXT, 0, 0, 0, 0, 0, 0, text);
}

static void reset_keys(void) {
  mx_wl.repeat_at = 0;
  if (mx_wl.compose) xkb_compose_state_unref(mx_wl.compose);
  if (mx_wl.keys) xkb_state_unref(mx_wl.keys);
  if (mx_wl.keymap) xkb_keymap_unref(mx_wl.keymap);
  mx_wl.compose = NULL;
  mx_wl.keys = NULL;
  mx_wl.keymap = NULL;
}

static void keyboard_keymap(void *data, struct wl_keyboard *keyboard, uint32_t format,
                             int32_t fd, uint32_t length) {
  (void)data; (void)keyboard;
  if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 || !length || !mx_wl.key_context) { close(fd); return; }
  char *bytes = mmap(NULL, length, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);
  if (bytes == MAP_FAILED) return;
  struct xkb_keymap *map = xkb_keymap_new_from_buffer(mx_wl.key_context, bytes,
    length - (bytes[length - 1] == 0), XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
  munmap(bytes, length);
  if (!map) return;

  reset_keys();
  mx_wl.keymap = map;
  mx_wl.keys = xkb_state_new(map);
  const char *locale = setlocale(LC_CTYPE, NULL);
  struct xkb_compose_table *table = locale ? xkb_compose_table_new_from_locale(mx_wl.key_context,
    locale, XKB_COMPOSE_COMPILE_NO_FLAGS) : NULL;
  if (table) {
    mx_wl.compose = xkb_compose_state_new(table, XKB_COMPOSE_STATE_NO_FLAGS);
    xkb_compose_table_unref(table);
  }
  mx_wl_keyboard_layout();
}

static void keyboard_enter(void *data, struct wl_keyboard *keyboard, uint32_t serial,
                            struct wl_surface *surface, struct wl_array *keys) {
  (void)data; (void)keyboard; (void)serial; (void)keys;
  MxWindow *window = mx_wl_find(surface);
  if (mx_wl.keyed != window) mx_wl_focus(mx_wl.keyed, false);
  mx_wl.keyed = window;
  mx_wl.repeat_at = 0;
  mx_wl_focus(window, true);
}

static void clear_keyboard(void) {
  mx_wl_focus(mx_wl.keyed, false);
  mx_wl.keyed = NULL;
  mx_wl.repeat_at = 0;
  if (mx_wl.compose) xkb_compose_state_reset(mx_wl.compose);
}

static void keyboard_leave(void *data, struct wl_keyboard *keyboard, uint32_t serial,
                            struct wl_surface *surface) {
  (void)data; (void)keyboard; (void)serial; (void)surface;
  clear_keyboard();
}

static void keyboard_key(void *data, struct wl_keyboard *keyboard, uint32_t serial, uint32_t time,
                          uint32_t key, uint32_t state) {
  (void)data; (void)keyboard; (void)time;
  mx_wl_input_serial(serial);
  if (state != WL_KEYBOARD_KEY_STATE_PRESSED) {
    if (mx_wl.repeat_key == key) mx_wl.repeat_at = 0;
    key_event(mx_wl.keyed, key, MX_KEY_RELEASE, false);
    return;
  }
  key_event(mx_wl.keyed, key, MX_KEY, false);
  if (mx_wl.keymap && mx_wl.repeat_rate > 0 && xkb_keymap_key_repeats(mx_wl.keymap, key + 8)) {
    mx_wl.repeat_key = key;
    mx_wl.repeat_at = g_get_monotonic_time() + (gint64)mx_wl.repeat_delay * 1000;
  }
}

static void keyboard_modifiers(void *data, struct wl_keyboard *keyboard, uint32_t serial,
                                uint32_t pressed, uint32_t latched, uint32_t locked, uint32_t group) {
  (void)data; (void)keyboard; (void)serial;
  if (!mx_wl.keys) return;
  enum xkb_state_component changed =
    xkb_state_update_mask(mx_wl.keys, pressed, latched, locked, 0, 0, group);
  if (changed & XKB_STATE_LAYOUT_EFFECTIVE) mx_wl_keyboard_layout();
  MxWindow *window = mx_wl.keyed;
  if (window && !window->closing) {
    int caps = xkb_state_mod_name_is_active(mx_wl.keys, XKB_MOD_NAME_CAPS, XKB_STATE_MODS_LOCKED);
    window->event(window->token, MX_MODIFIERS_CHANGED, 0, 0, 0, 0, 0,
      mx_wl_modifiers() | (caps > 0 ? MX_CAPS_LOCK : 0), NULL);
  }
}

static void keyboard_rate(void *data, struct wl_keyboard *keyboard, int32_t rate, int32_t delay) {
  (void)data; (void)keyboard;
  mx_wl.repeat_rate = MAX(0, rate);
  mx_wl.repeat_delay = MAX(0, delay);
  if (!mx_wl.repeat_rate) mx_wl.repeat_at = 0;
}

static const struct wl_keyboard_listener keyboard_listener = {
  .keymap = keyboard_keymap, .enter = keyboard_enter, .leave = keyboard_leave, .key = keyboard_key,
  .modifiers = keyboard_modifiers, .repeat_info = keyboard_rate,
};

int mx_wl_repeat_timeout(int timeout) {
  if (!mx_wl.repeat_at) return timeout;
  gint64 left = MAX(0, (mx_wl.repeat_at - g_get_monotonic_time() + 999) / 1000);
  return (int)MIN(INT32_MAX, timeout < 0 ? left : MIN(timeout, left));
}

void mx_wl_repeat(void) {
  if (!mx_wl.repeat_at || mx_wl.repeat_at > g_get_monotonic_time()) return;
  key_event(mx_wl.keyed, mx_wl.repeat_key, MX_KEY, true);
  mx_wl.repeat_at = g_get_monotonic_time() + G_TIME_SPAN_SECOND / MAX(1, mx_wl.repeat_rate);
}

static void close_keyboard(void) {
  if (!mx_wl.keyboard) return;
  clear_keyboard();
  if (wl_keyboard_get_version(mx_wl.keyboard) >= WL_KEYBOARD_RELEASE_SINCE_VERSION)
    wl_keyboard_release(mx_wl.keyboard);
  else wl_keyboard_destroy(mx_wl.keyboard);
  mx_wl.keyboard = NULL;
  reset_keys();
  mx_wl_keyboard_layout();
}

void mx_wl_keyboard_capability(bool active) {
  if (!active) close_keyboard();
  else if (!mx_wl.keyboard) {
    mx_wl.keyboard = wl_seat_get_keyboard(mx_wl.seat);
    wl_keyboard_add_listener(mx_wl.keyboard, &keyboard_listener, NULL);
  }
}

void mx_wl_keyboard_forget(MxWindow *window) {
  if (mx_wl.keyed == window) clear_keyboard();
}
