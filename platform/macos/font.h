#ifndef MOXY_UI_MACOS_FONT_H
#define MOXY_UI_MACOS_FONT_H

#import <CoreText/CoreText.h>
#include "../platform.h"

CTFontRef mx_font(float size, int font);
CTFontRef mx_face(float size, int font, const char *family, int weight, int slant,
  const char *fallbacks, const char *features, int effects);
void mx_line_glyphs(CTLineRef line, CFStringRef text, MxGlyphEmit emit, void *context);
CTLineRef mx_mac_copy_editor_line(const char *text, void *shape) CF_RETURNS_RETAINED;

#endif
