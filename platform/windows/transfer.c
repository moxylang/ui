#define COBJMACROS
#include "index.h"
#include "data.h"

#include <shlobj.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  IDataObject iface;
  LONG refs;
  HGLOBAL text, file;
} Transfer;

static HGLOBAL text_memory(const char *text) {
  WCHAR *wide = mx_win_utf16(text);
  if (!wide) return NULL;
  size_t bytes = (wcslen(wide) + 1) * sizeof(*wide);
  HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
  void *out = memory ? GlobalLock(memory) : NULL;
  if (out) {
    memcpy(out, wide, bytes);
    GlobalUnlock(memory);
  } else if (memory) {
    memory = GlobalFree(memory);
  }
  free(wide);
  return memory;
}

static HGLOBAL file_memory(const char *file) {
  WCHAR *path = mx_win_utf16(file);
  WCHAR *full = mx_win_existing_path(path);
  free(path);
  if (!full) return NULL;
  size_t length = wcslen(full);
  HGLOBAL memory = GlobalAlloc(GHND, sizeof(DROPFILES) + ((size_t)length + 2) * sizeof(*full));
  DROPFILES *header = memory ? GlobalLock(memory) : NULL;
  if (header) {
    *header = (DROPFILES){.pFiles = sizeof(*header), .fWide = TRUE};
    memcpy(header + 1, full, ((size_t)length + 1) * sizeof(*full));
    GlobalUnlock(memory);
  } else if (memory) {
    memory = GlobalFree(memory);
  }
  free(full);
  return memory;
}

static ULONG STDMETHODCALLTYPE retain(IDataObject *iface) {
  return (ULONG)InterlockedIncrement(&((Transfer *)iface)->refs);
}

static ULONG STDMETHODCALLTYPE release(IDataObject *iface) {
  Transfer *data = (Transfer *)iface;
  LONG refs = InterlockedDecrement(&data->refs);
  if (!refs) {
    if (data->text) GlobalFree(data->text);
    if (data->file) GlobalFree(data->file);
    free(data);
  }
  return (ULONG)refs;
}

static HRESULT STDMETHODCALLTYPE query(IDataObject *iface, REFIID iid, void **out) {
  if (!out) return E_POINTER;
  *out = NULL;
  if (!IsEqualIID(iid, &IID_IUnknown) && !IsEqualIID(iid, &IID_IDataObject)) return E_NOINTERFACE;
  *out = iface;
  retain(iface);
  return S_OK;
}

static HRESULT STDMETHODCALLTYPE query_data(IDataObject *iface, FORMATETC *format) {
  if (!format) return E_POINTER;
  Transfer *data = (Transfer *)iface;
  if (!(format->tymed & TYMED_HGLOBAL)) return DV_E_TYMED;
  if (format->dwAspect != DVASPECT_CONTENT) return DV_E_DVASPECT;
  if (format->lindex != -1) return DV_E_LINDEX;
  if ((format->cfFormat == CF_UNICODETEXT && data->text) ||
      (format->cfFormat == CF_HDROP && data->file)) return S_OK;
  return DV_E_FORMATETC;
}

static HRESULT STDMETHODCALLTYPE get_data(IDataObject *iface, FORMATETC *format, STGMEDIUM *out) {
  if (!out) return E_POINTER;
  *out = (STGMEDIUM){0};
  HRESULT result = query_data(iface, format);
  if (FAILED(result)) return result;
  Transfer *data = (Transfer *)iface;
  HGLOBAL source = format->cfFormat == CF_HDROP ? data->file : data->text;
  HGLOBAL copy = OleDuplicateData(source, format->cfFormat, GMEM_MOVEABLE);
  if (!copy) return E_OUTOFMEMORY;
  out->tymed = TYMED_HGLOBAL;
  out->hGlobal = copy;
  return S_OK;
}

static HRESULT STDMETHODCALLTYPE get_here(IDataObject *iface, FORMATETC *format, STGMEDIUM *out) {
  (void)iface; (void)format; (void)out;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE canonical(IDataObject *iface, FORMATETC *in, FORMATETC *out) {
  (void)iface;
  if (!in || !out) return E_POINTER;
  *out = *in;
  out->ptd = NULL;
  return DATA_S_SAMEFORMATETC;
}

static HRESULT STDMETHODCALLTYPE set_data(IDataObject *iface, FORMATETC *format, STGMEDIUM *data,
  BOOL free_data) {
  (void)iface; (void)format; (void)data; (void)free_data;
  return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE enumerator(IDataObject *iface, DWORD direction, IEnumFORMATETC **out) {
  if (!out) return E_POINTER;
  *out = NULL;
  if (direction != DATADIR_GET) return E_NOTIMPL;
  Transfer *data = (Transfer *)iface;
  FORMATETC formats[2];
  UINT count = 0;
  if (data->file) formats[count++] = mx_win_format(CF_HDROP);
  if (data->text) formats[count++] = mx_win_format(CF_UNICODETEXT);
  return SHCreateStdEnumFmtEtc(count, formats, out);
}

static HRESULT STDMETHODCALLTYPE advise(IDataObject *iface, FORMATETC *format, DWORD flags,
  IAdviseSink *sink, DWORD *connection) {
  (void)iface; (void)format; (void)flags; (void)sink;
  if (connection) *connection = 0;
  return OLE_E_ADVISENOTSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE unadvise(IDataObject *iface, DWORD connection) {
  (void)iface; (void)connection;
  return OLE_E_ADVISENOTSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE enum_advise(IDataObject *iface, IEnumSTATDATA **out) {
  (void)iface;
  if (out) *out = NULL;
  return OLE_E_ADVISENOTSUPPORTED;
}

static IDataObjectVtbl methods = {
  query, retain, release, get_data, get_here, query_data, canonical, set_data, enumerator,
  advise, unadvise, enum_advise,
};

IDataObject *mx_win_data(const char *text, const char *file) {
  Transfer *data = calloc(1, sizeof(*data));
  if (!data) return NULL;
  *data = (Transfer){.iface = {.lpVtbl = &methods}, .refs = 1,
    .text = text_memory(text), .file = file_memory(file)};
  if ((!text && !file) || (text && !data->text) || (file && !data->file)) {
    release(&data->iface);
    return NULL;
  }
  return &data->iface;
}
