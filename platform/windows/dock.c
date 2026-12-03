#define COBJMACROS
#include "index.h"

#include <shobjidl.h>
#include <initguid.h>
#include <propkey.h>
#include <stdlib.h>
#include <wchar.h>

typedef struct MxDockTasks {
  IObjectCollection *items;
  WCHAR program[32768];
} MxDockTasks;

int mxp_taskbar_supported(void) { return mx_win_on_ui_thread() && mx_win_ole_ready(); }

int mxp_taskbar_app_id(const char *id) {
  if (!mxp_taskbar_supported()) return 0;
  WCHAR *name = mx_win_utf16(id);
  BOOL result = name && *name && SUCCEEDED(SetCurrentProcessExplicitAppUserModelID(name));
  free(name);
  return result;
}

void *mxp_dock_menu_begin(void) {
  if (!mxp_taskbar_supported()) return NULL;
  MxDockTasks *tasks = calloc(1, sizeof(*tasks));
  if (!tasks) return NULL;
  DWORD capacity = sizeof(tasks->program) / sizeof(*tasks->program);
  DWORD length = GetModuleFileNameW(NULL, tasks->program, capacity);
  if (!length || length >= capacity || FAILED(CoCreateInstance(&CLSID_EnumerableObjectCollection,
      NULL, CLSCTX_INPROC_SERVER, &IID_IObjectCollection, (void **)&tasks->items))) {
    free(tasks);
    return NULL;
  }
  return tasks;
}

int mxp_taskbar_add(void *build, const char *title, int command) {
  MxDockTasks *tasks = build;
  if (!tasks || command < 0) return 0;
  IShellLinkW *link = NULL;
  HRESULT status = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
    &IID_IShellLinkW, (void **)&link);
  if (FAILED(status)) return 0;
  IPropertyStore *properties = NULL;
  PROPVARIANT value = {0};
  const PROPERTYKEY *property = &PKEY_AppUserModel_IsDestListSeparator;
  if (command) {
    WCHAR arguments[48];
    swprintf(arguments, sizeof(arguments) / sizeof(*arguments), L"--moxy-dock-task %d", command);
    property = &PKEY_Title;
    value.vt = VT_LPWSTR;
    value.pwszVal = mx_win_utf16(title);
    if (!value.pwszVal || !*value.pwszVal) status = E_INVALIDARG;
    if (SUCCEEDED(status)) status = IShellLinkW_SetPath(link, tasks->program);
    if (SUCCEEDED(status)) status = IShellLinkW_SetArguments(link, arguments);
  } else {
    value.vt = VT_BOOL;
    value.boolVal = VARIANT_TRUE;
  }
  if (SUCCEEDED(status)) status = IShellLinkW_QueryInterface(link, &IID_IPropertyStore,
    (void **)&properties);
  if (SUCCEEDED(status)) status = IPropertyStore_SetValue(properties, property, &value);
  if (SUCCEEDED(status)) status = IPropertyStore_Commit(properties);
  if (SUCCEEDED(status)) status = IObjectCollection_AddObject(tasks->items, (IUnknown *)link);
  if (command) free(value.pwszVal);
  if (properties) IPropertyStore_Release(properties);
  IShellLinkW_Release(link);
  return SUCCEEDED(status);
}

static HRESULT publish_tasks(MxDockTasks *tasks) {
  ICustomDestinationList *destination = NULL;
  HRESULT status = CoCreateInstance(&CLSID_DestinationList, NULL, CLSCTX_INPROC_SERVER,
    &IID_ICustomDestinationList, (void **)&destination);
  if (FAILED(status)) return status;
  WCHAR *app_id = NULL;
  if (SUCCEEDED(GetCurrentProcessExplicitAppUserModelID(&app_id)) && app_id)
    status = ICustomDestinationList_SetAppID(destination, app_id);
  CoTaskMemFree(app_id);
  IObjectArray *removed = NULL;
  UINT slots = 0;
  if (SUCCEEDED(status)) status = ICustomDestinationList_BeginList(destination, &slots,
    &IID_IObjectArray, (void **)&removed);
  if (removed) IObjectArray_Release(removed);
  if (SUCCEEDED(status)) {
    IObjectArray *items = NULL;
    UINT count = 0;
    status = IObjectCollection_QueryInterface(tasks->items, &IID_IObjectArray, (void **)&items);
    if (SUCCEEDED(status)) status = IObjectArray_GetCount(items, &count);
    if (SUCCEEDED(status) && count)
      status = ICustomDestinationList_AddUserTasks(destination, items);
    if (items) IObjectArray_Release(items);
    if (SUCCEEDED(status)) status = ICustomDestinationList_CommitList(destination);
    if (FAILED(status)) ICustomDestinationList_AbortList(destination);
  }
  ICustomDestinationList_Release(destination);
  return status;
}

int mxp_taskbar_end(void *build, int publish) {
  MxDockTasks *tasks = build;
  if (!tasks) return 0;
  HRESULT status = publish ? publish_tasks(tasks) : S_OK;
  IObjectCollection_Release(tasks->items);
  free(tasks);
  return SUCCEEDED(status);
}
