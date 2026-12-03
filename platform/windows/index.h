#ifndef MOXY_UI_WINDOWS_H
#define MOXY_UI_WINDOWS_H

#include "../platform.h"
#include "../frameclock.h"
#include "../wgpu/bridge.h"
#include <windows.h>
#include <shellapi.h>

#define MX_WM_ACCESS (WM_APP + 1)
#define MX_WM_DRAG (WM_APP + 2)
#define MX_WM_IME (WM_APP + 3)
#define MX_WM_TITLE_MOVE (WM_APP + 4)

typedef struct MxWinAccess MxWinAccess;
typedef struct MxWinDrop MxWinDrop;
typedef struct IDataObject IDataObject;

typedef struct MxWindow {
  struct MxWindow *next;
  HWND hwnd;
  HMONITOR frame_monitor;
  MxFrameClock frame_clock;
  MxGpuTarget *target;
  MxRenderer *renderer;
  int token;
  MxFrame draw;
  MxEvent event;
  MxAccessAction access;
  MxWinAccess *access_tree;
  MxWinDrop *drop;
  IDataObject *drag;
  float min_width, min_height, scale;
  float x, y;
  int cursor;
  WCHAR surrogate;
  RECT ime_caret;
  WINDOWPLACEMENT restore;
  LONG restore_style;
  int initial_mode, background;
  bool fullscreen;
  bool visible, blur_supported, client_titlebar;
  bool dirty, frame_requested, animated, closing, painting, inside, dragging, translate;
  bool editable, composing;
  bool ime_attached, ime_pending, ime_cancel, ime_caret_valid;
} MxWindow;

MxWindow *mx_win_find(int token);
void mx_win_displays_changed(void);
void mx_win_appearance_changed(void);
UINT mx_win_monitor_dpi(HMONITOR monitor);
double mx_win_monitor_hz(HMONITOR monitor);
bool mx_win_set_mode(MxWindow *window, int mode);
bool mx_win_fit_fullscreen(MxWindow *window, HMONITOR target);
char *mx_win_utf8(const WCHAR *wide, int length);
WCHAR *mx_win_utf16(const char *text);
WCHAR *mx_win_existing_path(const WCHAR *path);
char *mx_win_global_text(HGLOBAL handle);
int mx_win_modifiers(void);
int mx_win_keyboard_state(void);
void mx_win_keyboard_layout(void);
LRESULT mx_win_input(MxWindow *w, UINT kind, WPARAM key, LPARAM data, bool *handled);
void mx_win_ime_init(MxWindow *w);
void mx_win_ime_sync(MxWindow *w);
bool mx_win_ime_current(MxWindow *w);
LRESULT mx_win_ime_message(MxWindow *w, UINT kind, WPARAM key, LPARAM data, bool *handled);
void mx_win_cursor(MxWindow *w);
void mx_win_services_reset(void);
void mx_win_drop_register(MxWindow *w);
void mx_win_drop_revoke(MxWindow *w);
void mx_win_drop_files(MxWindow *w, HDROP files);
void mx_win_drag_start(MxWindow *w);
void mx_win_drag_clear(MxWindow *w);
bool mx_win_on_ui_thread(void);
bool mx_win_ole_ready(void);
bool mx_win_prompt_pending(int token);
void mx_win_prompt_close_owner(int token);
bool mx_win_prompts_poll(void);
void mx_win_prompts_reset(void);
MxWinAccess *mxa_new(HWND hwnd, UINT message, const char *title, int focused);
void mxa_free(MxWinAccess *tree);
LRESULT mxa_getobject(MxWinAccess *tree, WPARAM key, LPARAM data);
void mxa_focus(MxWinAccess *tree, int focused);
void mxa_set_title(MxWinAccess *tree, const char *title);
void mx_win_access_dispatch(MxWindow *w);

#endif
