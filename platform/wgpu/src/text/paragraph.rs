use std::borrow::Cow;
#[cfg(not(windows))]
use {
  cosmic_text::{AttrsList, FontSystem, ShapeLine, ShapeSpan, Shaping},
  unicode_bidi::{Level, ParagraphBidiInfo},
};

pub(super) fn flatten(text: &str) -> Cow<'_, str> {
  // layout receives one paragraph. Keep UTF-8 offsets when flattening explicit separators.
  fn space(ch: char) -> char {
    match ch {
      '\n' | '\r' | '\u{001c}'..='\u{001e}' => ' ',
      '\u{0085}' => '\u{00a0}',
      '\u{2028}' | '\u{2029}' => '\u{2002}',
      _ => ch,
    }
  }
  if text.chars().any(|ch| space(ch) != ch) {
    Cow::Owned(text.chars().map(space).collect())
  } else {
    Cow::Borrowed(text)
  }
}

#[cfg(not(windows))]
pub(super) fn directed_shape(
  fonts: &mut FontSystem,
  text: &str,
  attrs: &AttrsList,
  rtl: bool,
) -> ShapeLine {
  let base = if rtl { Level::rtl() } else { Level::ltr() };
  let bidi = ParagraphBidiInfo::new(text, Some(base));
  let levels = bidi.reordered_levels(0..text.len());
  let mut spans = Vec::new();
  let mut start = 0;
  for end in text
    .char_indices()
    .map(|(at, _)| at)
    .skip(1)
    .chain([text.len()])
  {
    if end < text.len() && levels[start] == levels[end] {
      continue;
    }
    if end > start {
      spans.push(ShapeSpan::new(
        fonts,
        text,
        attrs,
        start..end,
        rtl,
        levels[start],
        Shaping::Advanced,
      ));
    }
    start = end;
  }
  if text.contains('\t') {
    let mut x = 0.0;
    for glyph in spans
      .iter_mut()
      .flat_map(|span| &mut span.words)
      .flat_map(|word| &mut word.glyphs)
    {
      if text.get(glyph.start..glyph.end) == Some("\t") && glyph.x_advance > 0.0 {
        let interval = 8.0 * glyph.x_advance;
        glyph.x_advance = (1.0 + (x / interval).floor()) * interval - x;
      }
      x += glyph.x_advance;
    }
  }
  ShapeLine {
    rtl,
    spans,
    metrics_opt: attrs.defaults().metrics_opt.map(Into::into),
  }
}
