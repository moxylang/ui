#include "index.h"
#include "../type.h"

#include <limits.h>
#include <string.h>

int mx_ax_count(const char *text) {
  return (int)MIN(g_utf8_strlen(text, -1), INT_MAX);
}

int mx_ax_char_at_byte(const char *text, long offset) {
  long length = (long)strlen(text);
  offset = CLAMP(offset, 0, length);
  while (offset > 0 && ((unsigned char)text[offset] & 0xc0) == 0x80) offset--;
  return (int)g_utf8_pointer_to_offset(text, text + offset);
}

static const char *character(const char *text, int at, int count) {
  return g_utf8_offset_to_pointer(text, CLAMP(at, 0, count));
}

static bool select_text(MxAxNode *node, int from, int to, int count) {
  if (from < 0 || from > count || to < 0 || to > count) return false;
  return mx_ax_action(node, MX_AX_SELECT_TEXT, NULL,
    character(node->value, from, count) - node->value,
    character(node->value, to, count) - node->value);
}

static char *substring(const char *text, int from, int to, int count) {
  const char *start = character(text, from, count);
  const char *end = to < 0 ? text + strlen(text) : character(text, to, count);
  return g_strndup(start, end > start ? (gsize)(end - start) : 0);
}

static GVariant *segment(MxAxNode *node, int offset, unsigned granularity, int count) {
  if (offset < 0 || offset >= count) return g_variant_new("(sii)", "", -1, -1);
  int from = offset, to = offset + 1;
  if (granularity == ATSPI_TEXT_GRANULARITY_WORD || granularity == ATSPI_TEXT_GRANULARITY_SENTENCE) {
    long first, last;
    mxt_text_segment(node->value, character(node->value, offset, count) - node->value,
      granularity == ATSPI_TEXT_GRANULARITY_WORD, &first, &last);
    from = mx_ax_char_at_byte(node->value, first);
    to = mx_ax_char_at_byte(node->value, last);
  } else if (granularity == ATSPI_TEXT_GRANULARITY_LINE || granularity == ATSPI_TEXT_GRANULARITY_PARAGRAPH) {
    const char *text = node->value;
    const char *at = character(text, offset, count);
    const char *previous = g_strrstr_len(text, at - text, "\n");
    const char *following = strchr(at, '\n');
    from = previous ? g_utf8_pointer_to_offset(text, previous + 1) : 0;
    to = following ? g_utf8_pointer_to_offset(text, following + 1) : count;
  }
  char *text = substring(node->value, from, to, count);
  GVariant *reply = g_variant_new("(sii)", text, from, to);
  g_free(text);
  return reply;
}

GVariant *mx_ax_text(MxAxNode *node, const char *method, GVariant *args) {
  int count = mx_ax_count(node->value), first = 0, last = 0;
  if (g_str_equal(method, "GetText")) {
    g_variant_get(args, "(ii)", &first, &last);
    return g_variant_new("(@s)", g_variant_new_take_string(substring(node->value, first, last, count)));
  }
  if (g_str_equal(method, "GetCharacterAtOffset")) {
    g_variant_get(args, "(i)", &first);
    int codepoint = first < 0 || first >= count ? 0 : (int)g_utf8_get_char(character(node->value, first, count));
    return g_variant_new("(i)", codepoint);
  }
  if (g_str_equal(method, "GetStringAtOffset") || g_str_equal(method, "GetTextAtOffset")) {
    unsigned type;
    g_variant_get(args, "(iu)", &first, &type);
    if (g_str_equal(method, "GetTextAtOffset")) type = (type + 1) / 2;
    return segment(node, first, type, count);
  }
  GVariant *geometry = mx_ax_text_geometry(node, method, args, count);
  if (geometry) return geometry;
  int anchor = mx_ax_char_at_byte(node->value, node->anchor);
  int caret = mx_ax_char_at_byte(node->value, node->caret);
  if (g_str_equal(method, "GetNSelections")) return g_variant_new("(i)", anchor != caret ? 1 : 0);
  if (g_str_equal(method, "GetSelection")) {
    g_variant_get(args, "(i)", &first);
    if (first != 0 || anchor == caret) return g_variant_new("(ii)", -1, -1);
    return g_variant_new("(ii)", MIN(anchor, caret), MAX(anchor, caret));
  }
  if (g_str_equal(method, "SetCaretOffset")) {
    g_variant_get(args, "(i)", &first);
    return g_variant_new("(b)", select_text(node, first, first, count));
  }
  if (g_str_equal(method, "AddSelection")) {
    g_variant_get(args, "(ii)", &first, &last);
    return g_variant_new("(b)", anchor == caret && select_text(node, first, last, count));
  }
  if (g_str_equal(method, "SetSelection")) {
    int index;
    g_variant_get(args, "(iii)", &index, &first, &last);
    return g_variant_new("(b)", index == 0 && select_text(node, first, last, count));
  }
  if (g_str_equal(method, "RemoveSelection")) {
    g_variant_get(args, "(i)", &first);
    return g_variant_new("(b)", first == 0 && anchor != caret && select_text(node, caret, caret, count));
  }
  return NULL;
}

static bool edit(MxAxNode *node, const char *text, int first, int last, int count) {
  if (first < 0 || last < first || last > count) return false;
  return mx_ax_action(node, MX_AX_EDIT_TEXT, text, character(node->value, first, count) - node->value,
    character(node->value, last, count) - node->value);
}

GVariant *mx_ax_edit(MxAxNode *node, const char *method, GVariant *args) {
  int count = mx_ax_count(node->value), first, last;
  const char *text;
  if (g_str_equal(method, "SetTextContents")) {
    g_variant_get(args, "(&s)", &text);
    return g_variant_new("(b)", mx_ax_action(node, MX_AX_REPLACE_TEXT, text, 0, 0));
  }
  if (g_str_equal(method, "InsertText")) {
    g_variant_get(args, "(i&si)", &first, &text, &last);
    char *part = substring(text, 0, last, mx_ax_count(text));
    bool changed = edit(node, part, first, first, count);
    g_free(part);
    return g_variant_new("(b)", changed);
  }
  if (g_str_equal(method, "PasteText")) {
    g_variant_get(args, "(i)", &first);
    const char *copied = mxp_clipboard_read();
    return g_variant_new("(b)", copied && edit(node, copied, first, first, count));
  }
  if (g_str_equal(method, "DeleteText")) {
    g_variant_get(args, "(ii)", &first, &last);
    return g_variant_new("(b)", edit(node, "", first, last, count));
  }
  if (g_str_equal(method, "CopyText") || g_str_equal(method, "CutText")) {
    g_variant_get(args, "(ii)", &first, &last);
    if (!node->disabled && first >= 0 && last > first && last <= count) {
      char *copied = substring(node->value, first, last, count);
      mxp_clipboard_write(copied);
      g_free(copied);
      if (g_str_equal(method, "CutText")) edit(node, "", first, last, count);
    }
    return g_variant_new("()");
  }
  return NULL;
}
