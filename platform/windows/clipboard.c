#include "index.h"

#include <stdlib.h>
#include <string.h>

static HGLOBAL allocated(const uint8_t *bytes, size_t length) {
  HGLOBAL buffer = GlobalAlloc(GMEM_MOVEABLE, length);
  void *data = buffer ? GlobalLock(buffer) : NULL;
  if (!data) {
    if (buffer) GlobalFree(buffer);
    return NULL;
  }
  memcpy(data, bytes, length);
  GlobalUnlock(buffer);
  return buffer;
}

static uint8_t *read_format(UINT format, size_t *length) {
  if (!format) return NULL;
  HGLOBAL handle = GetClipboardData(format);
  if (!handle) return NULL;
  size_t size = GlobalSize(handle);
  if (!size || size > MX_CLIPBOARD_LIMIT) return NULL;
  const void *data = GlobalLock(handle);
  if (!data) return NULL;
  uint8_t *bytes = malloc(size);
  if (bytes) {
    memcpy(bytes, data, size);
    *length = size;
  }
  GlobalUnlock(handle);
  return bytes;
}

int mxp_image_clipboard(int token, int request, const uint8_t *png, size_t length,
                        MxClipboardResult complete) {
  MxWindow *window = mx_win_find(token);
  if (!window || !complete || (png && (!length || length > MX_CLIPBOARD_LIMIT))) return 0;
  UINT png_format = RegisterClipboardFormatW(L"PNG");
  if (!OpenClipboard(window->hwnd)) {
    complete(request, MX_CLIP_DENIED, NULL, 0);
    return 1;
  }
  uint8_t *bytes = NULL;
  int status = MX_CLIP_EMPTY;
  if (png) {
    HGLOBAL buffer = png_format ? allocated(png, length) : NULL;
    if (buffer && EmptyClipboard() && SetClipboardData(png_format, buffer)) {
      status = MX_CLIP_PNG;
    } else {
      if (buffer) GlobalFree(buffer);
      status = MX_CLIP_DENIED;
    }
    length = 0;
  } else {
    bytes = read_format(png_format, &length);
    if (bytes) {
      status = MX_CLIP_PNG;
    } else {
      bytes = read_format(CF_DIBV5, &length);
      if (!bytes) bytes = read_format(CF_DIB, &length);
      if (bytes) status = MX_CLIP_DIB;
    }
  }
  CloseClipboard();
  complete(request, status, bytes, length);
  free(bytes);
  return 1;
}

void mxp_cancel_image_clipboard(int request) { (void)request; }
