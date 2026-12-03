#ifndef MOXY_UI_PLATFORM_H
#define MOXY_UI_PLATFORM_H

#include <stdint.h>
#include <stddef.h>

typedef void (*MxFrame)(int window, void *frame, float width, float height, double time);
/* MX_MARK carries the selected UTF-8 byte range in key and modifiers, or -1 when absent. */
/* MX_DROP_OVER carries offered formats in key and returns the accepted format mask. */
/* MX_CLOSE_REQUEST is vetoed only when the event callback returns a negative value. */
/* MX_VISIBILITY carries the window's presentation state in key (1 visible, 0 hidden). */
typedef int (*MxEvent)(int window, int kind, float x, float y, float dx, float dy,
                       int key, int modifiers, const char *text);
typedef int (*MxAccessAction)(int window, const char *id, int command, const char *value,
                              long start, long end);
typedef int (*MxMenuAction)(int window, int command, uint64_t revision, int activate);
typedef void (*MxPathResult)(int request, int status, const char *value);

enum {
  MX_MOVE = 1, MX_LEAVE, MX_DOWN, MX_UP, MX_SCROLL, MX_KEY, MX_TEXT,
  MX_CLOSE, MX_BLUR, MX_FOCUS, MX_MARK, MX_DROP_OVER, MX_DROP_LEAVE, MX_DROP_FILE, MX_DROP_TEXT,
  MX_EDIT_TEXT, MX_GEOMETRY, MX_CLOSE_REQUEST, MX_VISIBILITY, MX_REPLACE_MARK, MX_KEY_RELEASE,
  MX_MODIFIERS_CHANGED,
};
// MX_DOWN and MX_UP reserve dx for a platform click count (zero if unavailable).

// MX_REPLACE_MARK borrows this payload instead of a string. Offsets are UTF-8 bytes.
typedef struct {
  const char *text;
  int replace_start, replace_end;
  int select_start, select_end;
  int mark_start, mark_end;
} MxMarkEdit;

enum { MX_SHIFT = 1, MX_CONTROL = 2, MX_ALT = 4, MX_COMMAND = 8 };
// Extra flags carried only by MX_MODIFIERS_CHANGED and MX_FOCUS.
// MX_FOCUS passes modifiers = -1 if the host has no initial snapshot.
enum { MX_CAPS_LOCK = 16, MX_FUNCTION = 32 };
enum { MX_KEY_UNHANDLED = 0, MX_KEY_HANDLED = 1, MX_KEY_PENDING = 2 };
enum { MX_ACCEPT_FILE = 1, MX_ACCEPT_TEXT = 2 };
enum { MX_ROLE_NONE, MX_ROLE_LABEL, MX_ROLE_BUTTON, MX_ROLE_CHECKBOX, MX_ROLE_SLIDER,
       MX_ROLE_TEXT_FIELD, MX_ROLE_IMAGE, MX_ROLE_TEXT_AREA, MX_ROLE_DIALOG };
static inline int mx_editable_text(int role) {
  return role == MX_ROLE_TEXT_FIELD || role == MX_ROLE_TEXT_AREA;
}
enum { MX_AX_DECREMENT = -1, MX_AX_PRESS, MX_AX_INCREMENT, MX_AX_FOCUS, MX_AX_REPLACE_TEXT,
       MX_AX_SET_VALUE, MX_AX_SELECT_TEXT, MX_AX_EDIT_TEXT };
enum {
  MX_KEY_A = 0, MX_KEY_S = 1, MX_KEY_D = 2, MX_KEY_F = 3, MX_KEY_H = 4, MX_KEY_G = 5,
  MX_KEY_Z = 6, MX_KEY_X = 7, MX_KEY_C = 8, MX_KEY_V = 9, MX_KEY_B = 11, MX_KEY_Q = 12,
  MX_KEY_W = 13, MX_KEY_E = 14, MX_KEY_R = 15, MX_KEY_Y = 16, MX_KEY_T = 17,
  MX_KEY_1 = 18, MX_KEY_2 = 19, MX_KEY_3 = 20, MX_KEY_4 = 21, MX_KEY_6 = 22, MX_KEY_5 = 23,
  MX_KEY_EQUAL = 24, MX_KEY_9 = 25, MX_KEY_7 = 26, MX_KEY_MINUS = 27, MX_KEY_8 = 28,
  MX_KEY_0 = 29, MX_KEY_RIGHT_BRACKET = 30, MX_KEY_O = 31, MX_KEY_U = 32,
  MX_KEY_LEFT_BRACKET = 33, MX_KEY_I = 34, MX_KEY_P = 35, MX_KEY_RETURN = 36,
  MX_KEY_L = 37, MX_KEY_J = 38, MX_KEY_QUOTE = 39, MX_KEY_K = 40, MX_KEY_SEMICOLON = 41,
  MX_KEY_BACKSLASH = 42, MX_KEY_COMMA = 43, MX_KEY_SLASH = 44, MX_KEY_N = 45,
  MX_KEY_M = 46, MX_KEY_PERIOD = 47, MX_KEY_TAB = 48, MX_KEY_SPACE = 49, MX_KEY_GRAVE = 50,
  MX_KEY_BACKSPACE = 51, MX_KEY_ESCAPE = 53, MX_KEY_F5 = 96, MX_KEY_F6 = 97, MX_KEY_F7 = 98,
  MX_KEY_F3 = 99, MX_KEY_F8 = 100, MX_KEY_F9 = 101, MX_KEY_F11 = 103, MX_KEY_F10 = 109,
  MX_KEY_F12 = 111, MX_KEY_HOME = 115, MX_KEY_PAGE_UP = 116, MX_KEY_DELETE = 117,
  MX_KEY_F4 = 118, MX_KEY_END = 119, MX_KEY_F2 = 120, MX_KEY_PAGE_DOWN = 121, MX_KEY_F1 = 122,
  MX_KEY_LEFT = 123, MX_KEY_RIGHT = 124, MX_KEY_DOWN = 125, MX_KEY_UP = 126,
};

const char *mxp_backend(void);
int mxp_primary_modifier(void);
void mxp_prepare(void);
double mxp_now(void);
void mxp_shutdown(void);
void mxp_run(void);
enum { MX_LOOP_FAILED, MX_LOOP_FINISHED, MX_LOOP_HOSTED };
int mxp_run_loop(int manual_lifetime);
void mxp_quit(void);
typedef struct { float x, y, w, h; } MxDisplayRect;
enum { MX_WINDOWED, MX_MAXIMIZED, MX_FULLSCREEN };
enum { MX_BACKGROUND_OPAQUE, MX_BACKGROUND_TRANSPARENT, MX_BACKGROUND_BLURRED };
enum { MX_COLOR_SRGB, MX_COLOR_DISPLAY_P3 };
typedef struct {
  uint64_t display_id;
  float x, y;
  int has_origin;
  int mode;
  int initially_hidden;
  int initially_unfocused;
  int fixed_size;
  int background;
  int client_titlebar;
  int color_space;
} MxWindowPlacement;
typedef struct {
  MxDisplayRect frame;
  float content_width, content_height;
  int has_origin;
} MxWindowGeometry;

int mxp_open_placed(int token, const char *title, float width, float height, float min_width,
  float min_height, const void *placement, MxFrame draw, MxEvent event, MxAccessAction access);
int mxp_open(int token, const char *title, float width, float height,
             float min_width, float min_height, MxFrame draw, MxEvent event, MxAccessAction access);
int mxp_window_geometry(int token, void *geometry);
int mxp_window_placement_supported(void);
int mxp_window_mode(int token);
int mxp_window_mode_supported(int token, int mode);
int mxp_set_window_mode(int token, int mode);
int mxp_resize_window(int token, float width, float height);
int mxp_set_window_title(int token, const char *title);
int mxp_window_color_space_supported(int color_space);
int mxp_transparent_windows_supported(void);
int mxp_blurred_windows_supported(void);
int mxp_window_background_supported(int token, int background);
int mxp_set_window_background(int token, int background);
static inline float mx_window_offset(float available, float size, float offset, int has_origin) {
  float range = available > size ? available - size : 0;
  if (!has_origin) return range / 2;
  if (!(offset > 0)) return 0;
  return offset < range ? offset : range;
}
void mxp_close(int token);
enum { MX_CHROME_CLIENT = 1, MX_CHROME_MAXIMIZED = 2, MX_CHROME_MINIMIZE = 4,
       MX_CHROME_MAXIMIZE = 8 };
enum { MX_TITLEBAR_HEIGHT = 38, MX_RESIZE_MARGIN = 5 };
enum { MX_WINDOW_MOVE, MX_WINDOW_MENU, MX_WINDOW_MINIMIZE, MX_WINDOW_MAXIMIZE };
typedef struct { float top, right, bottom, left; } MxChromeInsets;
int mxp_client_titlebar_supported(void);
int mxp_window_chrome(int token, void *insets);
int mxp_window_action(int token, int action);
int mxp_window_minimize_supported(int token);
int mxp_minimize_window(int token);
int mxp_unfocused_windows_supported(void);
void mxp_show(int token);
void mxp_redraw(int token);
void mxp_schedule_frame(int token);
void mxp_animate(int token, int active);
enum {
  MX_CURSOR_ARROW, MX_CURSOR_POINTER, MX_CURSOR_TEXT, MX_CURSOR_CROSSHAIR,
  MX_CURSOR_OPEN_HAND, MX_CURSOR_CLOSED_HAND,
  MX_CURSOR_W, MX_CURSOR_E, MX_CURSOR_EW, MX_CURSOR_N, MX_CURSOR_S, MX_CURSOR_NS,
  MX_CURSOR_NWSE, MX_CURSOR_NESW, MX_CURSOR_COLUMN, MX_CURSOR_ROW, MX_CURSOR_VERTICAL_TEXT,
  MX_CURSOR_FORBIDDEN, MX_CURSOR_LINK, MX_CURSOR_COPY, MX_CURSOR_MENU, MX_CURSOR_HIDDEN,
  MX_CURSOR_COUNT,
};
void mxp_cursor(int token, int cursor);
int mxp_drag_supported(void);
int mxp_drag_export(int token, const char *text, const char *file);
void mxp_clipboard_write(const char *text);
const char *mxp_clipboard_read(void);
#define MX_CLIPBOARD_LIMIT (64u * 1024 * 1024)
enum { MX_CLIP_PNG = 1, MX_CLIP_EMPTY, MX_CLIP_UNAVAILABLE, MX_CLIP_DENIED, MX_CLIP_DIB };
typedef void (*MxClipboardResult)(int request, int status, const uint8_t *bytes, size_t length);
int mxp_image_clipboard(int token, int request, const uint8_t *png, size_t length, MxClipboardResult);
void mxp_cancel_image_clipboard(int request);
typedef struct {
  uint64_t id;
  const char *name;
  MxDisplayRect bounds, visible_bounds;
  float scale;
  int primary;
  double refresh_hz;
} MxDisplay;
typedef void (*MxDisplayEmit)(void *context, const MxDisplay *display);
typedef void (*MxWindowEmit)(void *context, int token);
int mxp_window_stack(void *context, MxWindowEmit emit);
void mxp_displays(void *context, MxDisplayEmit emit);
uint64_t mxp_window_display(int token);
void mxp_watch_displays(void (*changed)(void));
typedef void (*MxKeyboardLayout)(const char *id, const char *name);
void mxp_watch_keyboard_layout(MxKeyboardLayout receive);
// match and label each have capacity bytes. On success, both are NUL-terminated.
int mxp_key_equivalent(const char *layout, const char *key, int modifiers,
  char *match, char *label, int capacity, int *match_modifiers);

enum MxAppearance {
  MX_APPEARANCE_SYSTEM = -1,
  MX_APPEARANCE_LIGHT,
  MX_APPEARANCE_VIBRANT_LIGHT,
  MX_APPEARANCE_DARK,
  MX_APPEARANCE_VIBRANT_DARK,
};
int mxp_appearance(void);
void mxp_watch_appearance(void (*changed)(void));
void mxp_set_appearance(int appearance);
enum MxPowerMode { MX_POWER_UNKNOWN, MX_POWER_LOW, MX_POWER_BALANCED, MX_POWER_HIGH };
int mxp_power_mode(void);
void mxp_watch_power(void (*changed)(void));
enum MxSleepStatus { MX_SLEEP_UNAVAILABLE, MX_SLEEP_READY, MX_WILL_SLEEP, MX_DID_WAKE };
void mxp_watch_system_sleep(void (*receive)(int));
typedef void (*MxIdleSleepResult)(int request, void *handle, const char *error);
void mxp_inhibit_idle_sleep(int request, const char *reason, MxIdleSleepResult complete);
void mxp_cancel_idle_sleep(int request);
void mxp_release_idle_sleep(void *handle);
int mxp_idle_sleep_active(void *handle);
int mxp_open_url(const char *url);
int mxp_open_with_system(const char *path);
int mxp_reveal_path(const char *path);
enum { MX_MENU_SUBMENU, MX_MENU_ACTION, MX_MENU_SEPARATOR };
int mxp_menu_supported(void);
void *mxp_menu_begin(void);
int mxp_menu_add(void *build, int parent, const char *title, int kind, int command);
void mxp_menu_end(void *build, uint64_t revision, MxMenuAction callback, int publish);
void *mxp_dock_menu_begin(void);
void mxp_dock_menu_end(void *build, uint64_t revision, MxMenuAction callback, int publish);
int mxp_taskbar_supported(void);
int mxp_taskbar_app_id(const char *id);
int mxp_taskbar_add(void *build, const char *title, int command);
int mxp_taskbar_end(void *build, int publish);
enum { MX_PATH_FILES = 1, MX_PATH_DIRECTORIES = 2, MX_PATH_MULTIPLE = 4, MX_PATH_SAVE = 8 };
enum { MX_PATH_ITEM = 1, MX_PATH_SELECTED, MX_PATH_CANCELLED, MX_PATH_ERROR };
int mxp_prompt_paths(int token, int request, int flags, const char *title,
  const char *directory, const char *name, MxPathResult result);
void mxp_cancel_path_prompt(int request);
int mxp_prompt_mixed_paths(void);

void mxp_layer_begin(void *frame);
void mxp_layer_end(void *frame);
void mxp_quad(void *frame, float x, float y, float w, float h,
              float cx, float cy, float cw, float ch, uint32_t top, uint32_t bottom,
              float radius, float border, uint32_t stroke, float opacity, int axis);
typedef struct {
  float rect[4], clip[4], first[4], second[4], values[4], stroke[4];
  float radius, border;
  int mode;
} MxShapePaint;
void mxp_fill_quad(void *frame, const MxShapePaint *shape);
typedef struct {
  float radii[4], widths[4];
  int dashed;
} MxQuadOutline;
void mxp_outline_quad(void *frame, const MxShapePaint *shape, const MxQuadOutline *outline);
typedef struct {
  float area[4], shape[4], mask[4], color[4], shape_radii[4], mask_radii[4];
  float blur_geometry[4], blur_radii[4], blur_powers[4], blur_weights[4];
  float blur;
  int mode;
} MxBoxShadow;
void mxp_box_shadow(void *frame, const MxBoxShadow *shadow);
void mxp_text_decoration(void *frame, float x, float y, float width,
  float cx, float cy, float cw, float ch, uint32_t color, float thickness, float opacity, int wavy);
typedef struct { float start, end; } MxUnderlineExclusion;
void mxp_text_decoration_excluding(void *frame, float x, float y, float width,
  float cx, float cy, float cw, float ch, uint32_t color, float thickness, float opacity, int wavy,
  const MxUnderlineExclusion *exclusions, size_t count);
float mxp_text_width(const char *text, float size, int font);
float mxp_text_min_width(const char *text, float size, int font);
float mxp_text_height(const char *text, float size, int font);
float mxp_text_baseline(const char *text, float size, int font);
enum { MX_TEXT_DEFAULT, MX_TEXT_GRAYSCALE, MX_TEXT_SUBPIXEL };
int mxp_subpixel_text_supported(int token);
int mxp_default_text_rendering(void);
void mxp_text_rendering(void *frame, int mode);
void mxp_text(void *frame, const char *text, float x, float y, float size, int font,
              uint32_t color, float cx, float cy, float cw, float ch, float opacity);
typedef struct {
  float ascent, descent, leading, cap_height, x_height;
  int units_per_em;
} MxFontMetrics;

int mxp_font_file(const char *path);
int mxp_font_data(const void *data, long length);
void mxp_font_families(void (*emit)(void *, const char *), void *context);
void mxp_font_metrics(float size, int font, const char *family, int weight, int slant,
  const char *fallbacks, void *metrics);
uint64_t mxp_font_resolve(int font, const char *family, int weight, int slant,
  const char *fallbacks, void (*emit)(void *, const char *), void *context);
void mxp_resolved_font_metrics(uint64_t face, float size, void *metrics);
typedef struct {
  uint32_t id;
  float advance;
  float left, top, width, height;
} MxGlyphMetrics;
void mxp_glyph_for_char(uint64_t face, uint32_t scalar, float size, void *metrics);
void *mxp_rich_new(void);
/* direction values are automatic (0), left to right (1), and right to left (2). */
int mxp_paragraph_direction(const char *text);
void mxp_rich_direction(void *line, int direction);
enum { MX_TEXT_BOLD = 1, MX_TEXT_ITALIC = 2 };
void mxp_rich_add(void *line, const char *text, float size, int font, uint32_t color, int effects,
  const char *family, int weight, int slant, const char *fallbacks, const char *features);
void mxp_rich_size(void *line, float *width, float *height, float *baseline);
typedef struct {
  long start, end;
  uint32_t id;
  int rtl;
  float x, y, advance, size;
  float left, top, width, height;
} MxShapedGlyph;
typedef void (*MxGlyphEmit)(void *, const void *, const char *);
void mxp_rich_glyphs(void *line, MxGlyphEmit emit, void *context);
void mxp_rich_wrap(void *line, float width, void (*emit)(void *, long), void *context);
long mxp_rich_hit(void *line, float x);
float mxp_rich_offset(void *line, long byte);
void mxp_rich_ranges(void *line, long start, long end, void (*emit)(void *, float, float),
  void *context);
void mxp_rich_paint(void *line, void *frame, float x, float y, float cx, float cy, float cw,
                    float ch, float opacity);
void mxp_rich_free(void *line);
long mxp_text_step(const char *text, long byte, int direction);
long mxp_text_word(const char *text, long byte, int direction);
void mxp_word_at(const char *text, long byte, long *from, long *to);
long mxp_text_break(const char *text, float size, int font, float width);
long mxp_text_hit(const char *text, float size, int font, float x);
float mxp_text_offset(const char *text, float size, int font, long byte);
void mxp_ime_anchor(int token, float x, float y, float height, const char *text, long start, long end);
#ifdef __APPLE__
void mxp_ime_layout(int token, const char *display, int marked);
void mxp_ime_update(int token, const char *text, long start, long end, int marked);
#endif
void mxp_ime_enable(int token, int active);

unsigned int mxp_path_begin(void *frame);
void mxp_path_edge(void *frame, float x, float y, float next_x, float next_y);
void mxp_path_end(void *frame, unsigned int start, float x, float y, float width, float height,
  float cx, float cy, float cw, float ch, uint32_t first, uint32_t second, uint32_t stroke,
  float stroke_width, float opacity, int axis, int rule);
void mxp_fill_path(void *frame, unsigned int start, const MxShapePaint *shape, int rule);
typedef struct {
  float rect[4], clip[4], radius, opacity;
  int fit, grayscale;
  float corner_radii[4];
} MxSurfacePaint;

int mxp_image(void *frame, const char *path, const MxSurfacePaint *paint, double time, double *delay);
int mxp_surface_rgba(void *frame, uint64_t id, uint64_t revision, const uint8_t *pixels,
  size_t length, int width, int height, int stride, const MxSurfacePaint *paint);
int mxp_surface_corevideo(void *frame, void *buffer, const MxSurfacePaint *paint);
int mxp_image_cached(void *frame, const char *path, const MxSurfacePaint *paint,
  double time, double *delay);
int mxp_watch_work(void (*ready)(void));
void mxp_wake(void);
int mxp_svg(void *frame, const char *source, int inline_data, float x, float y,
             float width, float height, float cx, float cy, float cw, float ch, float radius,
             float opacity, int fit, int tinted, uint32_t tint, const float *transform);
typedef struct {
  MxSurfacePaint image;
  int tinted;
  uint32_t tint;
  const float *transform;
} MxSvgPaint;
int mxp_svg_state(void *frame, const char *source, int inline_data, const MxSvgPaint *paint,
  uint64_t *ticket);

int mxp_snapshot(const char *path, int width, int height, MxFrame draw);
int mxp_snapshot_color_space(const char *path, int width, int height, int color_space, MxFrame draw);

void mxp_after(int token, double seconds, void (*run)(int));
void mxp_access_begin(int token);
int mxp_access_text_geometry(int token);
void mxp_access_text_line(int token, long start, long end, long next, float x, float y, float height,
  float cx, float cy, float cw, float ch, int upstream, const char *text, void *shape);
/* publish a container before its children; a null parent attaches to the window */
void mxp_access_add(int token, const char *id, const char *parent, int role, const char *label, const char *value,
  float x, float y, float w, float h, int focused, int focusable, int disabled, long anchor, long caret);
void mxp_access_end(int token);

#endif
