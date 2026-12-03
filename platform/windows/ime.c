#include "index.h"

#include <imm.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>

void mx_win_ime_init(MxWindow *w) {
  ImmAssociateContextEx(w->hwnd, NULL, 0);
}

bool mx_win_ime_current(MxWindow *w) {
  return w->editable && !w->ime_pending && !w->closing && GetFocus() == w->hwnd;
}

static void position_ime(MxWindow *w) {
  if (!w->ime_caret_valid || !mx_win_ime_current(w)) return;
  HIMC ime = ImmGetContext(w->hwnd);
  if (!ime) return;
  RECT caret = w->ime_caret;
  POINT at = {caret.left, caret.top};
  COMPOSITIONFORM form = {.dwStyle = CFS_POINT, .ptCurrentPos = at};
  CANDIDATEFORM candidate = {
    .dwStyle = CFS_EXCLUDE, .ptCurrentPos = at, .rcArea = caret,
  };
  ImmSetCompositionWindow(ime, &form);
  ImmSetCandidateWindow(ime, &candidate);
  ImmReleaseContext(w->hwnd, ime);
}

void mxp_ime_enable(int token, int active) {
  MxWindow *w = mx_win_find(token);
  if (!w) return;
  w->ime_cancel |= w->composing;
  w->composing = false;
  w->surrogate = 0;
  w->ime_caret_valid = false;
  w->editable = active != 0;
  // IMM can send messages synchronously. Finish moving Moxy focus before calling it.
  if (!w->ime_pending) w->ime_pending = PostMessageW(w->hwnd, MX_WM_IME, 0, 0) != 0;
}

void mx_win_ime_sync(MxWindow *w) {
  if (!w->ime_pending) return;
  // The default input context is shared by windows on this thread.
  if (w->ime_cancel && GetFocus() == w->hwnd) {
    HIMC ime = ImmGetContext(w->hwnd);
    if (ime) {
      ImmNotifyIME(ime, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
      ImmReleaseContext(w->hwnd, ime);
    }
  }
  if (w->ime_attached != w->editable &&
      ImmAssociateContextEx(w->hwnd, NULL, w->editable ? IACE_DEFAULT : 0))
    w->ime_attached = w->editable;
  w->ime_cancel = false;
  w->ime_pending = false;
  position_ime(w);
}

void mxp_ime_anchor(int token, float x, float y, float height, const char *text,
  long start, long end) {
  (void)text; (void)start; (void)end;
  MxWindow *w = mx_win_find(token);
  if (!w || !w->editable) return;
  double left = (double)x * w->scale, top = (double)y * w->scale;
  double bottom = top + fmax(1, (double)height * w->scale);
  if (!isfinite(left) || !isfinite(top) || !isfinite(bottom) ||
      left < LONG_MIN || left >= LONG_MAX || top < LONG_MIN || bottom > LONG_MAX) return;
  RECT caret = {(LONG)left, (LONG)top, (LONG)left + 1, (LONG)bottom};
  if (caret.bottom <= caret.top) caret.bottom = caret.top + 1;
  if (w->ime_caret_valid && EqualRect(&caret, &w->ime_caret)) return;
  w->ime_caret = caret;
  w->ime_caret_valid = true;
  position_ime(w);
}

static void clear_mark(MxWindow *w) {
  if (!w->composing) return;
  w->composing = false;
  w->surrogate = 0;
  w->event(w->token, MX_MARK, 0, 0, 0, 0, -1, -1, "");
}

static bool target_attribute(BYTE attribute) {
  return attribute == ATTR_TARGET_CONVERTED || attribute == ATTR_TARGET_NOTCONVERTED;
}

static void marked_range(HIMC ime, int length, int *start, int *end) {
  LONG cursor = ImmGetCompositionStringW(ime, GCS_CURSORPOS, NULL, 0);
  *start = *end = cursor >= 0 && cursor <= length ? (int)cursor : length;
  if (!length || ImmGetCompositionStringW(ime, GCS_COMPATTR, NULL, 0) != length) return;
  BYTE *attributes = malloc((size_t)length);
  if (!attributes) return;
  if (ImmGetCompositionStringW(ime, GCS_COMPATTR, attributes, length) == length) {
    int first = 0;
    while (first < length && !target_attribute(attributes[first])) first++;
    int at = *start;
    if (at > 0 && (at == length || !target_attribute(attributes[at]))) at--;
    if (at == length || !target_attribute(attributes[at])) at = first;
    if (at < length) {
      *start = at;
      *end = at + 1;
      while (*start > 0 && target_attribute(attributes[*start - 1])) (*start)--;
      while (*end < length && target_attribute(attributes[*end])) (*end)++;
    }
  }
  free(attributes);
}

static int byte_offset(const WCHAR *wide, int length, int units) {
  if (units > 0 && units < length && IS_HIGH_SURROGATE(wide[units - 1]) &&
      IS_LOW_SURROGATE(wide[units])) units--;
  return units ? WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, units,
    NULL, 0, NULL, NULL) : 0;
}

static void composition(MxWindow *w, HIMC ime, DWORD kind) {
  LONG bytes = ImmGetCompositionStringW(ime, kind, NULL, 0);
  if (bytes < 0 || bytes > 1024 * 1024 || bytes % sizeof(WCHAR)) return;
  if (!bytes) {
    clear_mark(w);
    return;
  }
  WCHAR *wide = malloc((size_t)bytes);
  if (!wide) return;
  if (ImmGetCompositionStringW(ime, kind, wide, bytes) == bytes) {
    int length = bytes / sizeof(*wide);
    char *text = mx_win_utf8(wide, length);
    if (text && kind == GCS_RESULTSTR) {
      w->composing = false;
      w->event(w->token, MX_TEXT, 0, 0, 0, 0, 0, 0, text);
    } else if (text) {
      int start, end;
      marked_range(ime, length, &start, &end);
      w->composing = true;
      w->event(w->token, MX_MARK, 0, 0, 0, 0,
        byte_offset(wide, length, start), byte_offset(wide, length, end), text);
    }
    free(text);
  }
  free(wide);
}

LRESULT mx_win_ime_message(MxWindow *w, UINT kind, WPARAM key, LPARAM data, bool *handled) {
  *handled = true;
  switch (kind) {
    case WM_IME_SETCONTEXT:
      return DefWindowProcW(w->hwnd, kind, key, data & ~ISC_SHOWUICOMPOSITIONWINDOW);
    case WM_IME_STARTCOMPOSITION:
      if (mx_win_ime_current(w)) {
        w->composing = true;
        w->surrogate = 0;
        position_ime(w);
      }
      break;
    case WM_IME_COMPOSITION: {
      if (!mx_win_ime_current(w)) break;
      if (!data) {
        clear_mark(w);
        break;
      }
      HIMC ime = ImmGetContext(w->hwnd);
      if (!ime) break;
      if (data & GCS_RESULTSTR) composition(w, ime, GCS_RESULTSTR);
      if ((data & (GCS_COMPSTR | GCS_CURSORPOS | GCS_COMPATTR)) && mx_win_ime_current(w))
        composition(w, ime, GCS_COMPSTR);
      ImmReleaseContext(w->hwnd, ime);
      break;
    }
    case WM_IME_ENDCOMPOSITION:
      if (mx_win_ime_current(w)) clear_mark(w);
      *handled = false;
      break;
    default:
      *handled = false;
  }
  return 0;
}
