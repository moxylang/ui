#define COBJMACROS
#include "index.h"
#include "data.h"

#include <limits.h>
#include <shlobj.h>
#include <stdlib.h>

struct MxWinDrop {
  IDropTarget iface;
  LONG refs;
  MxWindow *window;
  int offered;
};

static int emit(MxWindow *w, int kind, POINT at, int types, const char *value) {
  if (!w || w->closing) return 0;
  HWND hwnd = w->hwnd;
  int token = w->token;
  int result = w->event(token, kind, at.x / w->scale, at.y / w->scale, 0, 0,
    types, mx_win_modifiers(), value);
  w = mx_win_find(token);
  if (w && w->hwnd == hwnd && w->dirty) InvalidateRect(hwnd, NULL, FALSE);
  return result;
}

static bool file_list(HDROP files) {
  HGLOBAL memory = (HGLOBAL)files;
  SIZE_T size = GlobalSize(memory);
  if (size < sizeof(DROPFILES)) return false;
  const DROPFILES *header = GlobalLock(memory);
  if (!header) return false;
  SIZE_T offset = header->pFiles;
  bool terminated = false;
  if (offset >= sizeof(*header) && offset < size && (!header->fWide || offset % 2 == 0)) {
    const unsigned char *bytes = (const unsigned char *)header + offset;
    size_t step = header->fWide ? sizeof(WCHAR) : 1;
    bool zero = false;
    for (SIZE_T i = 0; i + step <= size - offset; i += step) {
      bool end = bytes[i] == 0 && (step == 1 || bytes[i + 1] == 0);
      if (end && zero) {
        terminated = true;
        break;
      }
      zero = end;
    }
  }
  GlobalUnlock(memory);
  return terminated;
}

static bool read_files(MxWindow *w, HDROP files, POINT at) {
  if (!file_list(files)) return false;
  bool accepted = false;
  int token = w->token;
  UINT count = DragQueryFileW(files, UINT_MAX, NULL, 0);
  for (UINT i = 0; i < count; i++) {
    w = mx_win_find(token);
    if (!w) break;
    UINT units = DragQueryFileW(files, i, NULL, 0);
    if (units == 0 || units > INT_MAX - 1) continue;
    WCHAR *wide = malloc(((size_t)units + 1) * sizeof(*wide));
    if (!wide) break;
    UINT length = DragQueryFileW(files, i, wide, units + 1);
    char *path = length == units ? mx_win_utf8(wide, (int)length) : NULL;
    free(wide);
    if (!path) continue;
    accepted |= emit(w, MX_DROP_FILE, at, 0, path) != 0;
    free(path);
  }
  return accepted;
}

void mx_win_drop_files(MxWindow *w, HDROP files) {
  POINT at;
  if (file_list(files) && DragQueryPoint(files, &at)) read_files(w, files, at);
  DragFinish(files);
}

static ULONG STDMETHODCALLTYPE retain(IDropTarget *iface) {
  MxWinDrop *drop = (MxWinDrop *)iface;
  return (ULONG)InterlockedIncrement(&drop->refs);
}

static ULONG STDMETHODCALLTYPE release(IDropTarget *iface) {
  MxWinDrop *drop = (MxWinDrop *)iface;
  LONG refs = InterlockedDecrement(&drop->refs);
  if (!refs) free(drop);
  return (ULONG)refs;
}

static HRESULT STDMETHODCALLTYPE query(IDropTarget *iface, REFIID iid, void **out) {
  if (!out) return E_POINTER;
  *out = NULL;
  if (!IsEqualIID(iid, &IID_IUnknown) && !IsEqualIID(iid, &IID_IDropTarget)) return E_NOINTERFACE;
  *out = iface;
  retain(iface);
  return S_OK;
}

static int formats(IDataObject *data) {
  if (!data) return 0;
  FORMATETC files = mx_win_format(CF_HDROP), text = mx_win_format(CF_UNICODETEXT);
  int offered = 0;
  if (IDataObject_QueryGetData(data, &files) == S_OK) offered |= MX_ACCEPT_FILE;
  if (IDataObject_QueryGetData(data, &text) == S_OK) offered |= MX_ACCEPT_TEXT;
  return offered;
}

static int hover(MxWinDrop *drop, POINTL screen, DWORD allowed, POINT *at) {
  MxWindow *w = drop->window;
  if (!w || w->closing) return 0;
  *at = (POINT){screen.x, screen.y};
  RECT client;
  bool inside = ScreenToClient(w->hwnd, at) && GetClientRect(w->hwnd, &client) && PtInRect(&client, *at);
  int types = inside && (allowed & DROPEFFECT_COPY) ? drop->offered : 0;
  return types & emit(w, MX_DROP_OVER, *at, types, NULL);
}

static HRESULT STDMETHODCALLTYPE over(IDropTarget *iface, DWORD keys, POINTL screen, DWORD *effect) {
  (void)keys;
  if (!effect) return E_POINTER;
  POINT at = {0};
  *effect = hover((MxWinDrop *)iface, screen, *effect, &at) ? DROPEFFECT_COPY : DROPEFFECT_NONE;
  return S_OK;
}

static HRESULT STDMETHODCALLTYPE enter(IDropTarget *iface, IDataObject *data, DWORD keys,
  POINTL screen, DWORD *effect) {
  MxWinDrop *drop = (MxWinDrop *)iface;
  drop->offered = formats(data);
  return over(iface, keys, screen, effect);
}

static HRESULT STDMETHODCALLTYPE leave(IDropTarget *iface) {
  MxWinDrop *drop = (MxWinDrop *)iface;
  drop->offered = 0;
  emit(drop->window, MX_DROP_LEAVE, (POINT){0}, 0, NULL);
  return S_OK;
}

static bool receive(MxWinDrop *drop, IDataObject *data, CLIPFORMAT type, POINT at) {
  FORMATETC format = mx_win_format(type);
  STGMEDIUM medium = {0};
  if (FAILED(IDataObject_GetData(data, &format, &medium))) return false;
  MxWindow *w = drop->window;
  bool accepted = false;
  if (w && !w->closing && medium.tymed == TYMED_HGLOBAL && medium.hGlobal) {
    if (type == CF_HDROP) {
      accepted = read_files(w, (HDROP)medium.hGlobal, at);
    } else {
      char *text = mx_win_global_text(medium.hGlobal);
      if (text) accepted = emit(w, MX_DROP_TEXT, at, 0, text) != 0;
      free(text);
    }
  }
  ReleaseStgMedium(&medium);
  return accepted;
}

static HRESULT STDMETHODCALLTYPE perform(IDropTarget *iface, IDataObject *data, DWORD keys,
  POINTL screen, DWORD *effect) {
  (void)keys;
  if (!effect) return E_POINTER;
  MxWinDrop *drop = (MxWinDrop *)iface;
  POINT at = {0};
  int types = data ? hover(drop, screen, *effect, &at) : 0;
  bool accepted = (types & MX_ACCEPT_FILE) && receive(drop, data, CF_HDROP, at);
  if (!accepted && (types & MX_ACCEPT_TEXT)) accepted = receive(drop, data, CF_UNICODETEXT, at);
  *effect = accepted ? DROPEFFECT_COPY : DROPEFFECT_NONE;
  leave(iface);
  return S_OK;
}

static IDropTargetVtbl methods = {query, retain, release, enter, over, leave, perform};

void mx_win_drop_register(MxWindow *w) {
  if (mx_win_ole_ready()) {
    MxWinDrop *drop = calloc(1, sizeof(*drop));
    if (drop) {
      *drop = (MxWinDrop){.iface = {.lpVtbl = &methods}, .refs = 1, .window = w};
      if (SUCCEEDED(RegisterDragDrop(w->hwnd, &drop->iface))) {
        w->drop = drop;
        return;
      }
      release(&drop->iface);
    }
  }
  DragAcceptFiles(w->hwnd, TRUE);
}

void mx_win_drop_revoke(MxWindow *w) {
  if (!w->drop) return;
  MxWinDrop *drop = w->drop;
  w->drop = NULL;
  drop->window = NULL;
  RevokeDragDrop(w->hwnd);
  release(&drop->iface);
}
