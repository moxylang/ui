#ifndef MOXY_LINUX_CURSOR_H
#define MOXY_LINUX_CURSOR_H

#include "../platform.h"

static const char *const mx_cursor_names[MX_CURSOR_COUNT] = {
  [MX_CURSOR_ARROW] = "default", [MX_CURSOR_POINTER] = "pointer", [MX_CURSOR_TEXT] = "text",
  [MX_CURSOR_CROSSHAIR] = "crosshair", [MX_CURSOR_OPEN_HAND] = "grab", [MX_CURSOR_CLOSED_HAND] = "grabbing",
  [MX_CURSOR_W] = "w-resize", [MX_CURSOR_E] = "e-resize", [MX_CURSOR_EW] = "ew-resize",
  [MX_CURSOR_N] = "n-resize", [MX_CURSOR_S] = "s-resize", [MX_CURSOR_NS] = "ns-resize",
  [MX_CURSOR_NWSE] = "nwse-resize", [MX_CURSOR_NESW] = "nesw-resize",
  [MX_CURSOR_COLUMN] = "col-resize", [MX_CURSOR_ROW] = "row-resize",
  [MX_CURSOR_VERTICAL_TEXT] = "vertical-text", [MX_CURSOR_FORBIDDEN] = "not-allowed",
  [MX_CURSOR_LINK] = "alias", [MX_CURSOR_COPY] = "copy", [MX_CURSOR_MENU] = "context-menu",
};

static const char *const mx_cursor_legacy[MX_CURSOR_COUNT] = {
  [MX_CURSOR_ARROW] = "left_ptr", [MX_CURSOR_POINTER] = "hand2", [MX_CURSOR_TEXT] = "xterm",
  [MX_CURSOR_CROSSHAIR] = "crosshair", [MX_CURSOR_OPEN_HAND] = "openhand",
  [MX_CURSOR_CLOSED_HAND] = "closedhand",
  [MX_CURSOR_W] = "left_side", [MX_CURSOR_E] = "right_side", [MX_CURSOR_EW] = "sb_h_double_arrow",
  [MX_CURSOR_N] = "top_side", [MX_CURSOR_S] = "bottom_side", [MX_CURSOR_NS] = "sb_v_double_arrow",
  [MX_CURSOR_NWSE] = "top_left_corner", [MX_CURSOR_NESW] = "top_right_corner",
  [MX_CURSOR_COLUMN] = "sb_h_double_arrow", [MX_CURSOR_ROW] = "sb_v_double_arrow",
  [MX_CURSOR_VERTICAL_TEXT] = "xterm", [MX_CURSOR_FORBIDDEN] = "crossed_circle",
  [MX_CURSOR_LINK] = "dnd-link", [MX_CURSOR_COPY] = "dnd-copy", [MX_CURSOR_MENU] = "left_ptr",
};

#endif
