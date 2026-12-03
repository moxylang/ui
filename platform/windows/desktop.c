#include "index.h"

#include <shellapi.h>
#include <shlobj.h>
#include <stdlib.h>
#include <wchar.h>

static WCHAR *packaged_path(const WCHAR *path) {
  if (*path == L'/' || *path == L'\\' || path[1] == L':') return NULL;
  WCHAR candidate[32768];
  DWORD capacity = sizeof(candidate) / sizeof(*candidate);
  DWORD length = GetModuleFileNameW(NULL, candidate, capacity);
  if (!length || length >= capacity) return NULL;
  WCHAR *separator = wcsrchr(candidate, L'\\');
  if (!separator) return NULL;
  size_t remaining = capacity - (size_t)(separator + 1 - candidate);
  size_t units = wcslen(path) + 1;
  if (units > remaining) return NULL;
  wmemcpy(separator + 1, path, units);
  return mx_win_existing_path(candidate);
}

static WCHAR *local_path(const char *path) {
  WCHAR *name = mx_win_utf16(path);
  if (!name || !*name) { free(name); return NULL; }
  WCHAR *absolute = mx_win_existing_path(name);
  if (!absolute) absolute = packaged_path(name);
  free(name);
  return absolute;
}

static BOOL shell_open(const WCHAR *target, PCIDLIST_ABSOLUTE item) {
  SHELLEXECUTEINFOW launch = {.cbSize = sizeof(launch), .hwnd = GetActiveWindow(),
    .fMask = SEE_MASK_FLAG_NO_UI | (item ? SEE_MASK_IDLIST : 0), .lpIDList = (void *)item,
    .lpVerb = L"open", .lpFile = target, .nShow = SW_SHOWNORMAL};
  return ShellExecuteExW(&launch);
}

int mxp_open_url(const char *url) {
  // one-letter schemes look like drive prefixes to the Windows shell
  if (!mx_win_on_ui_thread() || !url || !*url || url[1] == ':') return 0;
  WCHAR *target = mx_win_utf16(url);
  BOOL opened = target && shell_open(target, NULL);
  free(target);
  return opened;
}

int mxp_open_with_system(const char *path) {
  if (!mx_win_on_ui_thread()) return 0;
  WCHAR *target = local_path(path);
  BOOL opened = target && shell_open(target, NULL);
  free(target);
  return opened;
}

int mxp_reveal_path(const char *path) {
  if (!mx_win_on_ui_thread() || !mx_win_ole_ready()) return 0;
  WCHAR *target = local_path(path);
  if (!target) return 0;
  PIDLIST_ABSOLUTE item = NULL;
  HRESULT status = SHParseDisplayName(target, NULL, &item, 0, NULL);
  free(target);
  if (FAILED(status) || !item) return 0;
  BOOL opened = SHOpenFolderAndSelectItems(item, 0, NULL, 0) == S_OK;
  if (!opened && ILRemoveLastID(item)) opened = shell_open(NULL, item);
  CoTaskMemFree(item);
  return opened;
}
