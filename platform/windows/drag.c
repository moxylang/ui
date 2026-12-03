#define COBJMACROS
#include "index.h"
#include "data.h"

#include <stdlib.h>

typedef struct {
  IDropSource iface;
  LONG refs;
  HWND hwnd;
  int token;
} Source;

static bool exporting;

static ULONG STDMETHODCALLTYPE retain(IDropSource *iface) {
  return (ULONG)InterlockedIncrement(&((Source *)iface)->refs);
}

static ULONG STDMETHODCALLTYPE release(IDropSource *iface) {
  Source *source = (Source *)iface;
  LONG refs = InterlockedDecrement(&source->refs);
  if (!refs) free(source);
  return (ULONG)refs;
}

static HRESULT STDMETHODCALLTYPE query(IDropSource *iface, REFIID iid, void **out) {
  if (!out) return E_POINTER;
  *out = NULL;
  if (!IsEqualIID(iid, &IID_IUnknown) && !IsEqualIID(iid, &IID_IDropSource)) return E_NOINTERFACE;
  *out = iface;
  retain(iface);
  return S_OK;
}

static HRESULT STDMETHODCALLTYPE continue_drag(IDropSource *iface, BOOL escape, DWORD keys) {
  Source *source = (Source *)iface;
  MxWindow *w = mx_win_find(source->token);
  if (escape || !w || w->hwnd != source->hwnd) return DRAGDROP_S_CANCEL;
  return keys & MK_LBUTTON ? S_OK : DRAGDROP_S_DROP;
}

static HRESULT STDMETHODCALLTYPE feedback(IDropSource *iface, DWORD effect) {
  (void)iface; (void)effect;
  return DRAGDROP_S_USEDEFAULTCURSORS;
}

static IDropSourceVtbl methods = {query, retain, release, continue_drag, feedback};

int mxp_drag_supported(void) { return mx_win_ole_ready() && mx_win_on_ui_thread(); }

int mxp_drag_export(int token, const char *text, const char *file) {
  if (!mxp_drag_supported() || exporting || (!text && !file)) return 0;
  MxWindow *w = mx_win_find(token);
  if (!w || !w->dragging || w->drag || GetCapture() != w->hwnd) return 0;
  w->drag = mx_win_data(text, file);
  if (!w->drag) return 0;
  if (PostMessageW(w->hwnd, MX_WM_DRAG, 0, 0)) return 1;
  mx_win_drag_clear(w);
  return 0;
}

void mx_win_drag_clear(MxWindow *w) {
  IDataObject *data = w->drag;
  w->drag = NULL;
  if (data) IDataObject_Release(data);
}

void mx_win_drag_start(MxWindow *w) {
  IDataObject *data = w->drag;
  w->drag = NULL;
  if (!data) return;
  HWND hwnd = w->hwnd;
  int token = w->token;
  int button = GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
  if (!exporting && w->dragging && GetCapture() == hwnd && GetAsyncKeyState(button) < 0) {
    Source *source = malloc(sizeof(*source));
    if (source) {
      *source = (Source){.iface = {.lpVtbl = &methods}, .refs = 1, .hwnd = hwnd, .token = token};
      exporting = true;
      w->dragging = false;
      ReleaseCapture();
      InvalidateRect(hwnd, NULL, FALSE);
      DWORD effect = DROPEFFECT_NONE;
      // this pumps the window queue, so the Moxy input callback must have returned.
      DoDragDrop(data, &source->iface, DROPEFFECT_COPY, &effect);
      exporting = false;
      release(&source->iface);
      w = mx_win_find(token);
      if (w && w->hwnd == hwnd) {
        w->inside = false;
        w->event(token, MX_LEAVE, w->x, w->y, 0, 0, 0, mx_win_modifiers(), NULL);
      }
    }
  }
  IDataObject_Release(data);
}
