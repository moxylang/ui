use super::super::{Style, Wrap, paragraph};
use super::caret::{Carets, utf16_boundaries};
use super::draw::{ColorMark, Glyph, capture};
use super::font::{Fonts, System};
use std::ffi::c_long;
use std::sync::OnceLock;
use unicode_bidi::BidiInfo;
use windows::Win32::Graphics::DirectWrite::*;
use windows::core::Result;

#[derive(Default)]
pub(in crate::text) struct Shaped {
  text: String,
  layout: Option<IDWriteTextLayout>,
  colors: Vec<ColorMark>,
  metrics: DWRITE_TEXT_METRICS,
  rtl: bool,
  carets: OnceLock<Carets>,
  glyphs: OnceLock<Vec<Glyph>>,
}

fn make_layout(
  fonts: &Fonts,
  text: &str,
  spans: &[(usize, Style)],
  rtl: bool,
  wrap: Wrap,
  width: Option<f32>,
) -> Result<(IDWriteTextLayout, Vec<ColorMark>)> {
  let first = &spans[0].1;
  let family = fonts.primary(first);
  let format = unsafe {
    fonts.factory.CreateTextFormat(
      &family.name,
      &family.collection,
      first.native_weight(),
      first.native_slant(),
      DWRITE_FONT_STRETCH_NORMAL,
      first.size,
      &fonts.locale,
    )?
  };
  let mut colors = Vec::new();
  let text_utf16 = text.encode_utf16().collect::<Vec<_>>();
  unsafe {
    format.SetWordWrapping(match wrap {
      Wrap::None => DWRITE_WORD_WRAPPING_NO_WRAP,
      Wrap::Word => DWRITE_WORD_WRAPPING_WHOLE_WORD,
      Wrap::WordOrGlyph => DWRITE_WORD_WRAPPING_WRAP,
    })?;
    if rtl {
      format.SetReadingDirection(DWRITE_READING_DIRECTION_RIGHT_TO_LEFT)?;
      format.SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING)?;
    }
    if text.contains('\t') {
      // DirectWrite uses a single tab interval for the whole paragraph.
      let tab = fonts
        .factory
        .CreateTextLayout(&[32], &format, 4096.0, 4096.0)?;
      let mut space = DWRITE_TEXT_METRICS::default();
      if tab.GetMetrics(&mut space).is_ok() && space.widthIncludingTrailingWhitespace > 0.0 {
        format.SetIncrementalTabStop(8.0 * space.widthIncludingTrailingWhitespace)?;
      }
    }
    let max = 16_777_216.0;
    let width = width.unwrap_or(0.0).clamp(0.0, max);
    let layout = fonts
      .factory
      .CreateTextLayout(&text_utf16, &format, width, max)?;
    let (mut byte, mut position) = (0, 0);
    let mut previous = first;
    let mut alternate_size = false;
    for (end, style) in spans {
      let part = &text[byte..*end];
      let length = part.encode_utf16().count() as u32;
      let range = DWRITE_TEXT_RANGE {
        startPosition: position,
        length,
      };
      fonts.set_families(&layout, part, range, style)?;
      layout.SetFontWeight(style.native_weight(), range)?;
      layout.SetFontStyle(style.native_slant(), range)?;
      if previous.size != style.size {
        alternate_size = false;
      } else if previous.features != style.features {
        // a one-ULP size change forces a shaping run boundary, as in GPUI.
        alternate_size = !alternate_size;
      }
      let size = f32::from_bits(style.size.to_bits() + u32::from(alternate_size));
      layout.SetFontSize(size, range)?;
      if !style.features.is_empty() {
        let typography = fonts.factory.CreateTypography()?;
        for (tag, value) in &style.features {
          typography.AddFontFeature(DWRITE_FONT_FEATURE {
            nameTag: DWRITE_FONT_FEATURE_TAG(u32::from_le_bytes(*tag)),
            parameter: *value,
          })?;
        }
        layout.SetTypography(&typography, range)?;
      }
      if let Some(color) = style.color {
        let mark = ColorMark::new(color);
        layout.SetDrawingEffect(&mark.marker, range)?;
        colors.push(mark);
      }
      byte = *end;
      position += length;
      previous = style;
    }
    Ok((layout, colors))
  }
}

impl Shaped {
  pub fn new(
    text: &str,
    spans: &[(usize, Style)],
    fonts: &mut System,
    wrap: Wrap,
    width: Option<f32>,
  ) -> Self {
    Self::directed(text, spans, fonts, wrap, width, None)
  }

  pub fn directed(
    text: &str,
    spans: &[(usize, Style)],
    fonts: &mut System,
    wrap: Wrap,
    width: Option<f32>,
    direction: Option<bool>,
  ) -> Self {
    let paragraph = paragraph::flatten(text);
    let rtl = direction.unwrap_or_else(|| {
      BidiInfo::new(&paragraph, None)
        .paragraphs
        .first()
        .is_some_and(|p| p.level.is_rtl())
    });
    let mut shaped = Self {
      text: text.to_owned(),
      rtl,
      ..Self::default()
    };
    if let Some(fonts) = fonts.as_ref().filter(|_| !spans.is_empty()) {
      if let Ok((layout, colors)) = make_layout(fonts, &paragraph, spans, rtl, wrap, width) {
        if unsafe { layout.GetMetrics(&mut shaped.metrics) }.is_ok() {
          shaped.layout = Some(layout);
          shaped.colors = colors;
        }
      }
    }
    shaped
  }

  pub fn width(&self) -> f32 {
    self.metrics.widthIncludingTrailingWhitespace
  }

  pub fn min_width(&self) -> f32 {
    self
      .layout
      .as_ref()
      .and_then(|layout| unsafe { layout.DetermineMinWidth().ok() })
      .unwrap_or(0.0)
  }

  pub fn height(&self) -> f32 {
    self.metrics.height
  }

  fn lines(&self) -> Vec<DWRITE_LINE_METRICS> {
    let Some(layout) = &self.layout else {
      return Vec::new();
    };
    let mut lines = vec![DWRITE_LINE_METRICS::default(); self.metrics.lineCount as usize];
    let mut actual = 0;
    if unsafe { layout.GetLineMetrics(Some(&mut lines), &mut actual) }.is_err() {
      return Vec::new();
    }
    lines.truncate(actual as usize);
    lines
  }

  pub fn baseline(&self) -> f32 {
    self.lines().first().map_or(-1.0, |line| line.baseline)
  }

  pub fn wrap_breaks(
    text: &str,
    spans: &[(usize, Style)],
    fonts: &mut System,
    width: f32,
    direction: Option<bool>,
  ) -> Vec<usize> {
    Self::directed(
      text,
      spans,
      fonts,
      Wrap::WordOrGlyph,
      Some(width),
      direction,
    )
    .line_ends()
  }

  fn line_ends(&self) -> Vec<usize> {
    let boundaries = utf16_boundaries(&self.text);
    let mut at = 0;
    let mut result = Vec::new();
    for line in self.lines() {
      at += line.length;
      let endpoint = boundaries[boundaries.partition_point(|(utf16, _)| *utf16 <= at) - 1].1;
      if endpoint > result.last().copied().unwrap_or(0) {
        result.push(endpoint);
      }
    }
    if result.last().copied().unwrap_or(0) < self.text.len() {
      result.push(self.text.len());
    }
    result
  }

  fn carets(&self) -> &Carets {
    self
      .carets
      .get_or_init(|| Carets::new(self.layout.as_ref(), &self.text, self.rtl))
  }

  pub fn hit(&self, x: f32) -> c_long {
    self.carets().hit(x)
  }

  pub fn offset(&self, at: c_long) -> f32 {
    self.carets().offset(at)
  }

  pub fn ranges(&self, start: c_long, end: c_long) -> Vec<(f32, f32)> {
    self.carets().ranges(start, end)
  }

  pub fn geometry(&self) -> crate::text::TextGeometry {
    self.carets().geometry()
  }

  pub(super) fn glyphs(&self) -> &[Glyph] {
    self.glyphs.get_or_init(|| {
      self
        .layout
        .as_ref()
        .map_or_else(Vec::new, |layout| capture(layout, &self.colors))
    })
  }

  pub(in crate::text) fn inspect(&self, fonts: &Fonts) -> Vec<super::super::glyph::GlyphEntry> {
    self.layout.as_ref().map_or_else(Vec::new, |layout| {
      super::glyph::inspect(fonts, layout, &self.text)
    })
  }
}
