#include "../platform.h"
#include <stdbool.h>

// The host manages a single canvas and its own window chrome.
#pragma clang diagnostic ignored "-Wunused-parameter"

int mxp_window_placement_supported(void) { return 0; }
int mxp_client_titlebar_supported(void) { return 0; }
int mxp_window_chrome(int token, void *insets) { return 0; }
int mxp_window_action(int token, int action) { return 0; }
int mxp_window_minimize_supported(int token) { return 0; }
int mxp_minimize_window(int token) { return 0; }
int mxp_unfocused_windows_supported(void) { return 0; }
int mxp_drag_supported(void) { return 0; }
int mxp_drag_export(int token, const char *text, const char *file) { return 0; }
int mxp_open_with_system(const char *path) { return 0; }
int mxp_reveal_path(const char *path) { return 0; }

int mxp_menu_supported(void) { return 0; }
void *mxp_menu_begin(void) { return NULL; }
int mxp_menu_add(void *build, int parent, const char *title, int kind, int command) { return -1; }
void mxp_menu_end(void *build, uint64_t revision, MxMenuAction action, int publish) {}
void *mxp_dock_menu_begin(void) { return NULL; }
void mxp_dock_menu_end(void *build, uint64_t revision, MxMenuAction action, int publish) {}
int mxp_taskbar_supported(void) { return 0; }
int mxp_taskbar_app_id(const char *id) { return 0; }
int mxp_taskbar_add(void *build, const char *title, int command) { return 0; }
int mxp_taskbar_end(void *build, int publish) { return 0; }
int mxp_prompt_mixed_paths(void) { return 0; }
int mxp_snapshot(const char *path, int width, int height, MxFrame draw) { return 0; }
int mxp_snapshot_color_space(const char *path, int width, int height, int color_space, MxFrame draw) { return 0; }
int mxp_font_file(const char *path) { return 0; }

int mxp_access_text_geometry(int token) { return 0; }
void mxp_access_text_line(int token, long start, long end, long next, float x, float y, float height,
  float cx, float cy, float cw, float ch, int upstream, const char *text, void *shape) {}

int mxp_surface_corevideo(void *frame, void *buffer, const MxSurfacePaint *paint) { return 0; }
