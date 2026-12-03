#ifndef MOXY_UI_WINDOWS_DATA_H
#define MOXY_UI_WINDOWS_DATA_H

#include <ole2.h>

static inline FORMATETC mx_win_format(CLIPFORMAT format) {
  return (FORMATETC){format, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
}

IDataObject *mx_win_data(const char *text, const char *file);

#endif
