#include "index.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static char *clipboard;
static MxKeyboardLayout keyboard_layout;

char *mx_win_utf8(const WCHAR *wide, int length) {
  if (!wide || length == 0) return NULL;
  int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, length, NULL, 0, NULL, NULL);
  if (!bytes) return NULL;
  char *text = malloc((size_t)bytes + 1);
  if (!text) return NULL;
  if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, length, text, bytes, NULL, NULL)) {
    free(text);
    return NULL;
  }
  text[bytes] = 0;
  return text;
}

WCHAR *mx_win_utf16(const char *text) {
  if (!text) return NULL;
  int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
  if (!units) return NULL;
  WCHAR *wide = malloc((size_t)units * sizeof(*wide));
  if (!wide) return NULL;
  if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, wide, units)) {
    free(wide);
    return NULL;
  }
  return wide;
}

void mx_win_keyboard_layout(void) {
  if (!keyboard_layout) return;
  WCHAR identifier[KL_NAMELENGTH];
  if (!GetKeyboardLayoutNameW(identifier)) {
    keyboard_layout(NULL, NULL);
    return;
  }
  WCHAR path[100] = L"SYSTEM\\CurrentControlSet\\Control\\Keyboard Layouts\\";
  wcscat(path, identifier);
  WCHAR label[256];
  DWORD bytes = sizeof(label);
  char *id = mx_win_utf8(identifier, -1);
  char *name = RegGetValueW(HKEY_LOCAL_MACHINE, path, L"Layout Text", RRF_RT_REG_SZ,
    NULL, label, &bytes) == ERROR_SUCCESS ? mx_win_utf8(label, -1) : NULL;
  keyboard_layout(id, name && *name ? name : id);
  free(name);
  free(id);
}

void mxp_watch_keyboard_layout(MxKeyboardLayout receive) {
  keyboard_layout = receive;
  mx_win_keyboard_layout();
}

WCHAR *mx_win_existing_path(const WCHAR *path) {
  if (!path || !*path) return NULL;
  DWORD units = GetFullPathNameW(path, 0, NULL, NULL);
  WCHAR *full = units && units <= 32768 ? malloc((size_t)units * sizeof(*full)) : NULL;
  DWORD length = full ? GetFullPathNameW(path, units, full, NULL) : 0;
  if (length && length < units && GetFileAttributesW(full) != INVALID_FILE_ATTRIBUTES) return full;
  free(full);
  return NULL;
}

void mxp_clipboard_write(const char *text) {
  WCHAR *wide = mx_win_utf16(text ? text : "");
  if (!wide) return;
  size_t bytes = (wcslen(wide) + 1) * sizeof(*wide);
  HGLOBAL buffer = GlobalAlloc(GMEM_MOVEABLE, bytes);
  HWND owner = GetActiveWindow();
  void *target = buffer ? GlobalLock(buffer) : NULL;
  if (target) {
    memcpy(target, wide, bytes);
    GlobalUnlock(buffer);
    if (owner && OpenClipboard(owner)) {
      if (EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, buffer)) buffer = NULL;
      CloseClipboard();
    }
  }
  if (buffer) GlobalFree(buffer);
  free(wide);
}

char *mx_win_global_text(HGLOBAL handle) {
  char *copy = NULL;
  const WCHAR *text = handle ? GlobalLock(handle) : NULL;
  if (text) {
    SIZE_T limit = GlobalSize(handle) / sizeof(*text);
    SIZE_T length = 0;
    while (length < limit && text[length]) length++;
    if (length <= INT_MAX && length < limit)
      copy = length ? mx_win_utf8(text, (int)length) : calloc(1, 1);
    GlobalUnlock(handle);
  }
  return copy;
}

const char *mxp_clipboard_read(void) {
  free(clipboard);
  clipboard = NULL;
  if (!OpenClipboard(GetActiveWindow())) return NULL;
  clipboard = mx_win_global_text(GetClipboardData(CF_UNICODETEXT));
  CloseClipboard();
  if (clipboard && !*clipboard) {
    free(clipboard);
    clipboard = NULL;
  }
  return clipboard;
}

void mx_win_services_reset(void) {
  free(clipboard);
  clipboard = NULL;
}
