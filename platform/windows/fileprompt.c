#define COBJMACROS
#include "index.h"

#include <process.h>
#include <shobjidl.h>
#include <stdlib.h>

typedef struct Prompt {
  struct Prompt *next;
  int id, window, flags;
  HWND owner;
  HANDLE worker;
  LONG cancelled;
  WCHAR *title, *directory, *name;
  MxPathResult result;
  IFileDialog *dialog;
  HRESULT status;
  char **paths;
  DWORD count;
} Prompt;

static Prompt *prompts;
static _Thread_local Prompt *active;
static unsigned __stdcall show(void *data);

static Prompt *find(int id) {
  for (Prompt *prompt = prompts; prompt; prompt = prompt->next) {
    if (prompt->id == id) return prompt;
  }
  return NULL;
}

static void dispose(Prompt *prompt) {
  if (prompt->worker) CloseHandle(prompt->worker);
  for (DWORD i = 0; prompt->paths && i < prompt->count; i++) free(prompt->paths[i]);
  free(prompt->paths);
  free(prompt->title);
  free(prompt->directory);
  free(prompt->name);
  free(prompt);
}

int mxp_prompt_mixed_paths(void) { return 0; }

int mxp_prompt_paths(int token, int id, int flags, const char *title,
    const char *directory, const char *name, MxPathResult result) {
  MxWindow *window = mx_win_find(token);
  if (!mx_win_on_ui_thread() || !window || !result || find(id) || mx_win_prompt_pending(token))
    return 0;
  if ((flags & (MX_PATH_FILES | MX_PATH_DIRECTORIES)) == (MX_PATH_FILES | MX_PATH_DIRECTORIES))
    return 0;
  Prompt *prompt = calloc(1, sizeof(*prompt));
  if (!prompt) return 0;
  *prompt = (Prompt){.id = id, .window = token, .owner = window->hwnd, .flags = flags,
    .result = result,
    .title = mx_win_utf16(title), .directory = mx_win_utf16(directory), .name = mx_win_utf16(name)};
  if ((title && !prompt->title) || (directory && !prompt->directory) || (name && !prompt->name)) {
    dispose(prompt);
    return 0;
  }
  prompt->worker = (HANDLE)_beginthreadex(NULL, 0, show, prompt, 0, NULL);
  if (!prompt->worker) { dispose(prompt); return 0; }
  prompt->next = prompts;
  prompts = prompt;
  return 1;
}

static bool cancelled(Prompt *prompt) {
  return InterlockedCompareExchange(&prompt->cancelled, 0, 0);
}

void mxp_cancel_path_prompt(int id) {
  Prompt *prompt = find(id);
  if (prompt) InterlockedExchange(&prompt->cancelled, 1);
}

bool mx_win_prompt_pending(int token) {
  for (Prompt *prompt = prompts; prompt; prompt = prompt->next) {
    if (prompt->window == token) return true;
  }
  return false;
}

void mx_win_prompt_close_owner(int token) {
  for (Prompt *prompt = prompts; prompt; prompt = prompt->next) {
    if (prompt->window == token) InterlockedExchange(&prompt->cancelled, 1);
  }
}

static HRESULT prepare(Prompt *prompt, bool save) {
  const CLSID *type = save ? &CLSID_FileSaveDialog : &CLSID_FileOpenDialog;
  const IID *iid = save ? &IID_IFileSaveDialog : &IID_IFileOpenDialog;
  HRESULT status = CoCreateInstance(type, NULL, CLSCTX_INPROC_SERVER, iid,
    (void **)&prompt->dialog);
  if (FAILED(status)) return status;
  IFileDialog *dialog = prompt->dialog;
  FILEOPENDIALOGOPTIONS options = 0;
  status = IFileDialog_GetOptions(dialog, &options);
  if (FAILED(status)) return status;
  options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
  if (prompt->flags & MX_PATH_MULTIPLE) options |= FOS_ALLOWMULTISELECT;
  if (prompt->flags & MX_PATH_DIRECTORIES) options |= FOS_PICKFOLDERS;
  status = IFileDialog_SetOptions(dialog, options);
  if (FAILED(status)) return status;
  if (prompt->title) IFileDialog_SetTitle(dialog, prompt->title);
  if (save && prompt->name) IFileDialog_SetFileName(dialog, prompt->name);
  if (prompt->directory) {
    IShellItem *folder = NULL;
    if (SUCCEEDED(SHCreateItemFromParsingName(prompt->directory, NULL, &IID_IShellItem,
        (void **)&folder))) {
      IFileDialog_SetFolder(dialog, folder);
      IShellItem_Release(folder);
    }
  }
  return S_OK;
}

static char *item_path(IShellItem *item) {
  WCHAR *path = NULL;
  if (!item || FAILED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &path))) return NULL;
  char *text = mx_win_utf8(path, -1);
  CoTaskMemFree(path);
  return text;
}

static char **selected(Prompt *prompt, bool save, DWORD *count) {
  IShellItemArray *items = NULL;
  IShellItem *item = NULL;
  if (save || !(prompt->flags & MX_PATH_MULTIPLE)) {
    if (FAILED(IFileDialog_GetResult(prompt->dialog, &item))) return NULL;
    *count = 1;
  } else {
    IFileOpenDialog *dialog = (IFileOpenDialog *)prompt->dialog;
    if (FAILED(IFileOpenDialog_GetResults(dialog, &items))) return NULL;
    IShellItemArray_GetCount(items, count);
  }
  char **paths = *count ? calloc(*count, sizeof(*paths)) : NULL;
  if (paths && item) paths[0] = item_path(item);
  if (paths && items) {
    for (DWORD i = 0; i < *count; i++) {
      IShellItem *entry = NULL;
      if (SUCCEEDED(IShellItemArray_GetItemAt(items, i, &entry))) {
        paths[i] = item_path(entry);
        IShellItem_Release(entry);
      }
    }
  }
  if (item) IShellItem_Release(item);
  if (items) IShellItemArray_Release(items);
  return paths;
}

static BOOL CALLBACK close_dialog(HWND window, LPARAM unused) {
  (void)unused;
  WCHAR type[16];
  if (GetClassNameW(window, type, 16) && !lstrcmpW(type, L"#32770"))
    PostMessageW(window, WM_CLOSE, 0, 0);
  return TRUE;
}

static void CALLBACK cancel_dialog(HWND window, UINT kind, UINT_PTR timer, DWORD time) {
  (void)window; (void)kind; (void)timer; (void)time;
  if (active && cancelled(active)) EnumThreadWindows(GetCurrentThreadId(), close_dialog, 0);
}

static unsigned __stdcall show(void *data) {
  Prompt *prompt = data;
  prompt->status = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  if (FAILED(prompt->status)) return 0;
  bool save = (prompt->flags & MX_PATH_SAVE) != 0;
  active = prompt;
  UINT_PTR timer = SetTimer(NULL, 0, 50, cancel_dialog);
  prompt->status = timer ? prepare(prompt, save) : E_FAIL;
  if (SUCCEEDED(prompt->status) && !cancelled(prompt)) {
    prompt->status = IFileDialog_Show(prompt->dialog, prompt->owner);
    if (SUCCEEDED(prompt->status) && !cancelled(prompt))
      prompt->paths = selected(prompt, save, &prompt->count);
  }
  active = NULL;
  if (timer) KillTimer(NULL, timer);
  if (prompt->dialog) IFileDialog_Release(prompt->dialog);
  CoUninitialize();
  return 0;
}

static void complete(Prompt *prompt) {
  if (cancelled(prompt)) return;
  bool valid = prompt->paths != NULL;
  for (DWORD i = 0; prompt->paths && i < prompt->count; i++) {
    if (!prompt->paths[i]) valid = false;
  }
  MxPathResult result = prompt->result;
  if (valid) {
    for (DWORD i = 0; i < prompt->count; i++) result(prompt->id, MX_PATH_ITEM, prompt->paths[i]);
    result(prompt->id, MX_PATH_SELECTED, NULL);
  } else if (prompt->status == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
    result(prompt->id, MX_PATH_CANCELLED, NULL);
  } else {
    result(prompt->id, MX_PATH_ERROR,
      "Windows could not open the file picker or read its selection.");
  }
}

bool mx_win_prompts_poll(void) {
  for (;;) {
    Prompt **at = &prompts;
    while (*at && WaitForSingleObject((*at)->worker, 0) != WAIT_OBJECT_0) at = &(*at)->next;
    Prompt *prompt = *at;
    if (!prompt) return prompts != NULL;
    *at = prompt->next;
    complete(prompt);
    dispose(prompt);
  }
}

void mx_win_prompts_reset(void) {
  for (Prompt *prompt = prompts; prompt; prompt = prompt->next)
    InterlockedExchange(&prompt->cancelled, 1);
  // native modal loops may send synchronously to the owner during teardown
  while (mx_win_prompts_poll()) {
    MsgWaitForMultipleObjectsEx(0, NULL, 25, QS_SENDMESSAGE, MWMO_INPUTAVAILABLE);
    MSG message;
    PeekMessageW(&message, NULL, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
  }
}
