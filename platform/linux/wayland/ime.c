#include "index.h"

#include <limits.h>
#include <math.h>
#include <string.h>

enum { SurroundingLimit = 4000 };

static long text_length(const char *text) { return text ? (long)strlen(text) : 0; }

static void state_commit(void) {
  zwp_text_input_v3_commit(mx_wl.text_input);
  mx_wl.ime_serial++;
}

static void update_state(MxWindow *window) {
  MxWlWindow *w = mx_wl_window(window);
  if (!mx_wl.ime_enabled || mx_wl.ime_waiting) return;
  if (w->surrounding) {
    long first = MIN(w->anchor, w->caret);
    long last = MAX(w->anchor, w->caret);
    if (last - first <= SurroundingLimit) {
      long length = text_length(w->surrounding);
      long start = MAX(0, first - (SurroundingLimit - (last - first)) / 2);
      while (start < first && ((unsigned char)w->surrounding[start] & 0xc0) == 0x80) start++;
      long end = MIN(length, start + SurroundingLimit);
      while (end > last && ((unsigned char)w->surrounding[end] & 0xc0) == 0x80) end--;
      char *slice = g_strndup(w->surrounding + start, end - start);
      zwp_text_input_v3_set_surrounding_text(mx_wl.text_input, slice, w->caret - start, w->anchor - start);
      g_free(slice);
    }
  }
  zwp_text_input_v3_set_content_type(mx_wl.text_input, ZWP_TEXT_INPUT_V3_CONTENT_HINT_NONE,
    ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NORMAL);
  zwp_text_input_v3_set_cursor_rectangle(mx_wl.text_input, w->ime_x, w->ime_y, 1, w->ime_height);
  state_commit();
}

static void reset_pending(void) {
  g_clear_pointer(&mx_wl.preedit, g_free);
  g_clear_pointer(&mx_wl.commit, g_free);
  mx_wl.preedit_start = mx_wl.preedit_end = -1;
  mx_wl.delete_before = mx_wl.delete_after = 0;
}

static void mark(MxWindow *window, const char *text, int start, int end) {
  window->composing = text && *text;
  if (!window->closing) window->event(window->token, MX_MARK, 0, 0, 0, 0, start, end, text);
}

static void clear_mark(MxWindow *window) {
  if (window && window->composing) mark(window, "", -1, -1);
}

static void enable_current(void) {
  MxWindow *window = mx_wl.ime_window;
  if (!window || !mx_wl_window(window)->editable || mx_wl.ime_enabled) return;
  zwp_text_input_v3_enable(mx_wl.text_input);
  mx_wl.ime_enabled = true;
  mx_wl.ime_waiting = false;
  update_state(window);
}

static void enter(void *data, struct zwp_text_input_v3 *input, struct wl_surface *surface) {
  (void)data; (void)input;
  mx_wl.ime_window = mx_wl_find(surface);
  enable_current();
}

static void leave(void *data, struct zwp_text_input_v3 *input, struct wl_surface *surface) {
  (void)data; (void)input; (void)surface;
  clear_mark(mx_wl.ime_window);
  mx_wl.ime_enabled = false;
  mx_wl.ime_waiting = false;
  mx_wl.ime_window = NULL;
  reset_pending();
}

static void preedit(void *data, struct zwp_text_input_v3 *input, const char *text,
                     int32_t start, int32_t end) {
  (void)data; (void)input;
  g_free(mx_wl.preedit);
  mx_wl.preedit = g_strdup(text);
  mx_wl.preedit_start = start;
  mx_wl.preedit_end = end;
}

static void commit(void *data, struct zwp_text_input_v3 *input, const char *text) {
  (void)data; (void)input;
  g_free(mx_wl.commit);
  mx_wl.commit = g_strdup(text);
}

static void delete(void *data, struct zwp_text_input_v3 *input, uint32_t before, uint32_t after) {
  (void)data; (void)input;
  mx_wl.delete_before = before;
  mx_wl.delete_after = after;
}

static void done(void *data, struct zwp_text_input_v3 *input, uint32_t serial) {
  (void)data; (void)input;
  MxWindow *window = mx_wl.ime_window;
  bool waited = mx_wl.ime_waiting;
  mx_wl.ime_waiting = serial != mx_wl.ime_serial;
  if (window && !window->closing && mx_wl.ime_enabled) {
    MxWlWindow *w = mx_wl_window(window);
    if (mx_wl.delete_before || mx_wl.delete_after) {
      long from = MAX(0, MIN(w->anchor, w->caret) - (long)mx_wl.delete_before);
      long to = MIN(text_length(w->surrounding), MAX(w->anchor, w->caret) + (long)mx_wl.delete_after);
      window->event(window->token, MX_EDIT_TEXT, 0, 0, 0, 0, MIN(from, INT_MAX), MIN(to, INT_MAX),
        mx_wl.commit ? mx_wl.commit : "");
    } else if (mx_wl.commit) {
      window->event(window->token, MX_TEXT, 0, 0, 0, 0, 0, 0, mx_wl.commit);
    }
    if (window->composing || mx_wl.preedit)
      mark(window, mx_wl.preedit ? mx_wl.preedit : "", mx_wl.preedit_start, mx_wl.preedit_end);
    if (waited && !mx_wl.ime_waiting) {
      // the next draw sends coherent surrounding text and cursor state.
      w->ime_height = -1;
      window->dirty = true;
    }
  }
  reset_pending();
}

static const struct zwp_text_input_v3_listener listener = {
  .enter = enter, .leave = leave, .preedit_string = preedit, .commit_string = commit,
  .delete_surrounding_text = delete, .done = done,
};

void mx_wl_ime_open(void) {
  if (!mx_wl.ime_manager || !mx_wl.seat || mx_wl.text_input) return;
  mx_wl.text_input = zwp_text_input_manager_v3_get_text_input(mx_wl.ime_manager, mx_wl.seat);
  zwp_text_input_v3_add_listener(mx_wl.text_input, &listener, NULL);
}

void mx_wl_ime_close(void) {
  clear_mark(mx_wl.ime_window);
  if (mx_wl.text_input) zwp_text_input_v3_destroy(mx_wl.text_input);
  mx_wl.text_input = NULL;
  mx_wl.ime_window = NULL;
  mx_wl.ime_enabled = false;
  mx_wl.ime_waiting = false;
  mx_wl.ime_serial = 0;
  reset_pending();
}

void mx_wl_ime_enable(MxWindow *window, int active) {
  MxWlWindow *w = mx_wl_window(window);
  w->editable = active != 0;
  g_clear_pointer(&w->surrounding, g_free);
  w->ime_height = 0;
  if (mx_wl.compose) xkb_compose_state_reset(mx_wl.compose);
  if (mx_wl.ime_window != window || !mx_wl.text_input) return;
  if (mx_wl.ime_enabled) {
    clear_mark(window);
    reset_pending();
    zwp_text_input_v3_disable(mx_wl.text_input);
    state_commit();
    mx_wl.ime_enabled = false;
  }
  enable_current();
}

void mx_wl_ime_forget(MxWindow *window) {
  if (mx_wl.ime_window != window) return;
  mx_wl_ime_enable(window, false);
  mx_wl.ime_window = NULL;
}

void mx_wl_ime_anchor(MxWindow *window, float x, float y, float height, const char *text,
                      long anchor, long caret) {
  if (!mx_wl.text_input) return;
  MxWlWindow *w = mx_wl_window(window);
  int left = (int)roundf(x), top = (int)roundf(y), extent = (int)roundf(height);
  bool changed = left != w->ime_x || top != w->ime_y || extent != w->ime_height ||
    anchor != w->anchor || caret != w->caret || g_strcmp0(text, w->surrounding) != 0;
  if (!changed) return;
  if (g_strcmp0(text, w->surrounding) != 0) {
    g_free(w->surrounding);
    w->surrounding = g_strdup(text);
  }
  w->anchor = CLAMP(anchor, 0, text_length(text));
  w->caret = CLAMP(caret, 0, text_length(text));
  w->ime_x = left;
  w->ime_y = top;
  w->ime_height = extent;
  if (mx_wl.ime_window == window) update_state(window);
}
