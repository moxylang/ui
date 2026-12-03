#include "index.h"
#include "../type.h"

#include <math.h>

typedef struct {
  int x, y;
  float scale;
} Coordinates;

static Coordinates coordinates(MxAxNode *node, MxWindow *window, unsigned coord) {
  Coordinates result = {.scale = mx_window_input_scale(window)};
  if (coord == ATSPI_COORD_TYPE_SCREEN || (coord == ATSPI_COORD_TYPE_PARENT && node->role == MX_AX_WINDOW))
    mx_window_geometry(window, &result.x, &result.y, NULL, NULL);
  else if (coord == ATSPI_COORD_TYPE_PARENT && node->parent && node->parent->role == MX_ROLE_DIALOG) {
    result.x = -(int)floorf(node->parent->rect[0] / result.scale);
    result.y = -(int)floorf(node->parent->rect[1] / result.scale);
  }
  return result;
}

static void project(Coordinates at, float left, float top, float right, float bottom, int *rect) {
  rect[0] = at.x + (int)floorf(left / at.scale);
  rect[1] = at.y + (int)floorf(top / at.scale);
  rect[2] = right > left ? (int)ceilf(right / at.scale) + at.x - rect[0] : 0;
  rect[3] = bottom > top ? (int)ceilf(bottom / at.scale) + at.y - rect[1] : 0;
}

void mx_ax_extents(MxAxNode *node, unsigned coord, int *rect) {
  MxWindow *window = mx_find_window(node->token);
  if (!window) {
    for (int i = 0; i < 4; i++) rect[i] = 0;
    return;
  }
  Coordinates at = coordinates(node, window, coord);
  if (node->role == MX_AX_WINDOW) {
    rect[0] = at.x;
    rect[1] = at.y;
    mx_window_geometry(window, NULL, NULL, &rect[2], &rect[3]);
    return;
  }
  float *box = node->rect;
  project(at, box[0], box[1], box[0] + box[2], box[1] + box[3], rect);
}

typedef struct {
  GArray **cells;
  long start, length;
  float x, left, top, right, bottom;
} TextLine;

static void add_cell(void *data, long from, long to, float left, float right) {
  TextLine *line = data;
  MxAxCell cell = {line->start + from, line->start + to,
    fmaxf(line->left, line->x + left), line->top, fminf(line->right, line->x + right), line->bottom};
  if (from >= to || to > line->length || cell.left >= cell.right) return;
  if (!*line->cells) *line->cells = g_array_new(FALSE, FALSE, sizeof(MxAxCell));
  g_array_append_val(*line->cells, cell);
}

void mx_ax_collect_line(GArray **cells, long start, long end, float x, float y, float height,
  float cx, float cy, float cw, float ch, const char *text, void *shape) {
  TextLine line = {cells, start, end - start, x, cx, fmaxf(y, cy), cx + cw, fminf(y + height, cy + ch)};
  if (text && end > start && cw > 0 && line.top < line.bottom)
    mxt_access_cells(text, shape, &line, add_cell);
}

static bool text_coordinates(MxAxNode *node, unsigned coord, Coordinates *at) {
  if (!node->text_cells || !mx_ax_showing(node) || coord > ATSPI_COORD_TYPE_PARENT)
    return false;
  MxWindow *window = mx_find_window(node->token);
  if (!window) return false;
  *at = coordinates(node, window, coord);
  return true;
}

static void range_extents(MxAxNode *node, long from, long to, unsigned coord, int *rect) {
  Coordinates at;
  if (from >= to || !text_coordinates(node, coord, &at)) return;
  float left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
  for (guint i = 0; i < node->text_cells->len; i++) {
    const MxAxCell *cell = &g_array_index(node->text_cells, MxAxCell, i);
    if (from >= cell->to || to <= cell->from) continue;
    left = fminf(left, cell->left);
    top = fminf(top, cell->top);
    right = fmaxf(right, cell->right);
    bottom = fmaxf(bottom, cell->bottom);
  }
  if (right > left) project(at, left, top, right, bottom, rect);
}

static int offset_at_point(MxAxNode *node, int x, int y, unsigned coord) {
  Coordinates at;
  if (!text_coordinates(node, coord, &at)) return -1;
  float px = ((float)x - at.x + 0.5f) * at.scale;
  float py = ((float)y - at.y + 0.5f) * at.scale;
  for (guint i = 0; i < node->text_cells->len; i++) {
    const MxAxCell *cell = &g_array_index(node->text_cells, MxAxCell, i);
    if (px >= cell->left && px < cell->right && py >= cell->top && py < cell->bottom)
      return mx_ax_char_at_byte(node->value, cell->from);
  }
  return -1;
}

GVariant *mx_ax_text_geometry(MxAxNode *node, const char *method, GVariant *args, int count) {
  int first, last;
  unsigned coord;
  if (g_str_equal(method, "GetOffsetAtPoint")) {
    g_variant_get(args, "(iiu)", &first, &last, &coord);
    return g_variant_new("(i)", offset_at_point(node, first, last, coord));
  }
  if (g_str_equal(method, "GetCharacterExtents")) {
    g_variant_get(args, "(iu)", &first, &coord);
    last = first < count ? first + 1 : first;
  } else if (g_str_equal(method, "GetRangeExtents")) {
    g_variant_get(args, "(iiu)", &first, &last, &coord);
    if (last == -1) last = count;
  } else return NULL;

  int rect[4] = {0};
  if (first >= 0 && first < last && last <= count) {
    const char *start = g_utf8_offset_to_pointer(node->value, first);
    const char *end = g_utf8_offset_to_pointer(start, last - first);
    range_extents(node, start - node->value, end - node->value, coord, rect);
  }
  return g_variant_new("(iiii)", rect[0], rect[1], rect[2], rect[3]);
}

static bool contains(MxAxNode *node, int x, int y, unsigned coord) {
  int rect[4];
  mx_ax_extents(node, coord, rect);
  return x >= rect[0] && y >= rect[1] && x < rect[0] + rect[2] && y < rect[1] + rect[3];
}

static MxAxNode *child_at(MxAxNode *node, int x, int y, unsigned coord) {
  if (!node->children) return NULL;
  for (guint i = node->children->len; i > 0; i--) {
    MxAxNode *child = g_ptr_array_index(node->children, i - 1);
    if (!contains(child, x, y, coord)) continue;
    MxAxNode *nested = child_at(child, x, y, coord);
    return nested ? nested : child;
  }
  return NULL;
}

GVariant *mx_ax_component(MxAxNode *node, const char *method, GVariant *args) {
  if (g_str_equal(method, "GetAlpha")) return g_variant_new("(d)", 1.0);
  if (g_str_equal(method, "GetLayer")) return g_variant_new("(u)",
    node->role == MX_AX_WINDOW ? ATSPI_LAYER_WINDOW : ATSPI_LAYER_WIDGET);
  if (g_str_equal(method, "GetMDIZOrder")) return g_variant_new("(n)", (gint16)-1);
  if (g_str_equal(method, "GrabFocus")) {
    MxWindow *window = mx_find_window(node->token);
    if (!window || node->disabled) return g_variant_new("(b)", FALSE);
    if (node->role == MX_AX_WINDOW) return g_variant_new("(b)", mx_raise_window(window));
    bool focused = node->focusable && mx_ax_action(node, MX_AX_FOCUS, NULL, 0, 0);
    if (focused) mx_raise_window(window);
    return g_variant_new("(b)", focused);
  }
  if (g_str_equal(method, "Contains") || g_str_equal(method, "GetAccessibleAtPoint")) {
    int x, y;
    unsigned coord;
    g_variant_get(args, "(iiu)", &x, &y, &coord);
    if (g_str_equal(method, "Contains")) return g_variant_new("(b)", contains(node, x, y, coord));
    if (coord == ATSPI_COORD_TYPE_PARENT) {
      MxWindow *window = mx_find_window(node->token);
      if (window) {
        Coordinates at = coordinates(node, window, coord);
        x -= at.x;
        y -= at.y;
      }
      coord = ATSPI_COORD_TYPE_WINDOW;
    }
    return g_variant_new("(@(so))", mx_ax_ref(child_at(node, x, y, coord)));
  }

  int rect[4];
  unsigned coord = ATSPI_COORD_TYPE_WINDOW;
  if (g_str_equal(method, "GetSize")) {
    mx_ax_extents(node, coord, rect);
    return g_variant_new("(ii)", rect[2], rect[3]);
  }
  g_variant_get(args, "(u)", &coord);
  mx_ax_extents(node, coord, rect);
  if (g_str_equal(method, "GetPosition")) return g_variant_new("(ii)", rect[0], rect[1]);
  if (g_str_equal(method, "GetExtents")) return g_variant_new("((iiii))", rect[0], rect[1], rect[2], rect[3]);
  return NULL;
}
