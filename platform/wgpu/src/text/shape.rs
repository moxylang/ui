use super::{Style, Wrap, paragraph, wrap};
use cosmic_text::{
  Attrs, AttrsList, BufferLine, FontSystem, Hinting, LayoutLine, LineEnding, ShapeLine, ShapeWord,
  Shaping,
};
use std::ffi::c_long;
use std::sync::OnceLock;
use unicode_segmentation::UnicodeSegmentation;

pub(super) struct Shaped {
  text: String,
  pub rows: Vec<LayoutLine>,
  rtl: bool,
  stops: OnceLock<Vec<Stop>>,
}

struct Stop {
  start: usize,
  end: usize,
  left: f32,
  right: f32,
  rtl: bool,
}

impl Stop {
  fn leading(&self) -> f32 {
    if self.rtl { self.right } else { self.left }
  }

  fn trailing(&self) -> f32 {
    if self.rtl { self.left } else { self.right }
  }

  fn hit(&self, x: f32) -> usize {
    let right_half = x >= (self.left + self.right) * 0.5;
    if right_half == self.rtl {
      self.start
    } else {
      self.end
    }
  }
}

fn feature_boundaries(spans: &[(usize, Style)]) -> Vec<usize> {
  spans
    .windows(2)
    .filter(|pair| pair[0].1.features != pair[1].1.features)
    .map(|pair| pair[0].0)
    .collect()
}

fn styled_attributes(fonts: &mut FontSystem, text: &str, spans: &[(usize, Style)]) -> AttrsList {
  let mut attrs = AttrsList::new(&Attrs::new());
  let mut start = 0;
  for (end, style) in spans {
    style.add(fonts, &text[start..*end], start, &mut attrs);
    start = *end;
  }
  attrs
}

fn shape_features(
  fonts: &mut FontSystem,
  text: &str,
  attrs: &AttrsList,
  boundaries: &[usize],
  direction: Option<bool>,
) -> ShapeLine {
  let mut line = match direction {
    Some(rtl) => paragraph::directed_shape(fonts, text, attrs, rtl),
    None => ShapeLine::new(fonts, text, attrs, Shaping::Advanced, 8),
  };
  if boundaries.is_empty() {
    return line;
  }
  // cosmic-text groups words by typeface. Split only the words with an OpenType change.
  for span in &mut line.spans {
    for word in &mut span.words {
      let Some(start) = word.glyphs.iter().map(|glyph| glyph.start).min() else {
        continue;
      };
      let end = word
        .glyphs
        .iter()
        .map(|glyph| glyph.end)
        .max()
        .unwrap_or(start);
      let first = boundaries.partition_point(|split| *split <= start);
      let last = boundaries.partition_point(|split| *split < end);
      if first >= last {
        continue;
      }
      let ranges = std::iter::once(start).chain(boundaries[first..last].iter().copied());
      let ends = boundaries[first..last]
        .iter()
        .copied()
        .chain(std::iter::once(end));
      word.glyphs.clear();
      for (start, end) in ranges.zip(ends) {
        let run = ShapeWord::new(
          fonts,
          text,
          attrs,
          start..end,
          span.level,
          word.blank,
          Shaping::Advanced,
        );
        word.glyphs.extend(run.glyphs);
      }
      if line.rtl {
        word.glyphs.reverse();
      }
    }
  }
  line
}

impl Shaped {
  pub fn new(
    text: &str,
    spans: &[(usize, Style)],
    fonts: &mut FontSystem,
    wrap: Wrap,
    width: Option<f32>,
  ) -> Self {
    Self::directed(text, spans, fonts, wrap, width, None)
  }

  pub fn directed(
    text: &str,
    spans: &[(usize, Style)],
    fonts: &mut FontSystem,
    wrap: Wrap,
    width: Option<f32>,
    direction: Option<bool>,
  ) -> Self {
    let line = paragraph::flatten(text);
    let wrap = match wrap {
      Wrap::None => cosmic_text::Wrap::None,
      Wrap::Word => cosmic_text::Wrap::Word,
      Wrap::WordOrGlyph => cosmic_text::Wrap::WordOrGlyph,
    };
    let size = spans.first().map_or(14.0, |(_, style)| style.size);
    let attrs = styled_attributes(fonts, &line, spans);
    let boundaries = feature_boundaries(spans);
    let (rows, rtl) = if fonts.db().is_empty() {
      (Vec::new(), false)
    } else if boundaries.is_empty() && direction.is_none() {
      let mut buffer = BufferLine::new(line, LineEnding::None, attrs, Shaping::Advanced);
      let rows = buffer
        .layout(fonts, size, width, wrap, None, 8, Hinting::Disabled)
        .to_vec();
      (rows, buffer.shape_opt().is_some_and(|shape| shape.rtl))
    } else {
      let shape = shape_features(fonts, &line, &attrs, &boundaries, direction);
      (
        shape.layout(size, width, wrap, None, None, Hinting::Disabled),
        shape.rtl,
      )
    };
    Self {
      text: text.to_owned(),
      rows,
      rtl,
      stops: OnceLock::new(),
    }
  }

  pub fn min_width(&self) -> f32 {
    self.width()
  }

  pub fn width(&self) -> f32 {
    self.rows.iter().map(|row| row.w).fold(0.0, f32::max)
  }

  pub fn height(&self) -> f32 {
    self
      .rows
      .iter()
      .map(|row| row.max_ascent + row.max_descent)
      .sum()
  }

  pub fn baseline(&self) -> f32 {
    self.rows.first().map_or(-1.0, |row| row.max_ascent)
  }

  pub fn wrap_breaks(
    text: &str,
    spans: &[(usize, Style)],
    fonts: &mut FontSystem,
    width: f32,
    direction: Option<bool>,
  ) -> Vec<usize> {
    let shaped = Self::directed(
      text,
      spans,
      fonts,
      Wrap::WordOrGlyph,
      Some(width),
      direction,
    );
    let native_ends = match shaped.line_ends(width) {
      Some(ends) if ends.len() < 2 || !shaped.has_rtl_glyphs() => return ends,
      ends => ends,
    };

    // opposite-direction runs can overflow, and joining scripts change shape at line boundaries.
    let text = paragraph::flatten(text);
    let attrs = styled_attributes(fonts, &text, spans);
    let boundaries = feature_boundaries(spans);
    let size = spans.first().map_or(14.0, |(_, style)| style.size);
    let mut fits = |start, end| {
      let end = wrap::visible_end(&text, start, end);
      if end == start {
        return true;
      }
      let mut clipped = AttrsList::new(&Attrs::new());
      for (range, attrs) in attrs.spans_iter() {
        let from = range.start.max(start);
        let to = range.end.min(end);
        if from < to {
          clipped.add_span(from - start..to - start, &attrs.as_attrs());
        }
      }
      let first = boundaries.partition_point(|split| *split <= start);
      let last = boundaries.partition_point(|split| *split < end);
      let splits: Vec<_> = boundaries[first..last]
        .iter()
        .map(|split| *split - start)
        .collect();
      let measured = shape_features(
        fonts,
        &text[start..end],
        &clipped,
        &splits,
        Some(shaped.rtl),
      )
      .layout(
        size,
        None,
        cosmic_text::Wrap::None,
        None,
        None,
        Hinting::Disabled,
      )
      .first()
      .map_or(0.0, |row| row.w);
      measured <= width + 0.01
    };
    if let Some(ends) = native_ends {
      let mut start = 0;
      if ends.iter().all(|&end| {
        let fits = fits(start, end);
        start = end;
        fits
      }) {
        return ends;
      }
    }
    wrap::logical_breaks(&text, fits)
  }

  fn has_rtl_glyphs(&self) -> bool {
    self.rtl
      || self
        .rows
        .iter()
        .any(|row| row.glyphs.iter().any(|glyph| glyph.level.is_rtl()))
  }

  fn line_ends(&self, width: f32) -> Option<Vec<usize>> {
    let mut ends = Vec::with_capacity(self.rows.len());
    let mut previous_end = None;
    for row in &self.rows {
      if row.w > width + 0.01 {
        return None;
      }
      let Some(start) = row.glyphs.iter().map(|glyph| glyph.start).min() else {
        continue;
      };
      if let Some(end) = previous_end {
        if start < end
          || start <= ends.last().copied().unwrap_or(0)
          || !wrap::grapheme_boundary(&self.text, start)
        {
          return None;
        }
        ends.push(start);
      }
      previous_end = row.glyphs.iter().map(|glyph| glyph.end).max();
    }
    if !self.text.is_empty() {
      ends.push(self.text.len());
    }
    Some(ends)
  }

  fn stops(&self) -> &[Stop] {
    self.stops.get_or_init(|| {
      let Some(row) = self.rows.first() else {
        return Vec::new();
      };
      let mut stops = Vec::new();
      for cluster in row
        .glyphs
        .chunk_by(|a, b| a.start == b.start && a.end == b.end)
      {
        let first = &cluster[0];
        let Some(text) = self.text.get(first.start..first.end) else {
          continue;
        };
        let left = cluster
          .iter()
          .map(|glyph| glyph.x)
          .fold(f32::INFINITY, f32::min);
        let right = cluster
          .iter()
          .map(|glyph| glyph.x + glyph.w)
          .fold(left, f32::max);
        let count = text.graphemes(true).count();
        if count == 0 {
          continue;
        }
        let step = (right - left) / count as f32;
        let rtl = first.level.is_rtl();
        for (i, (start, grapheme)) in text.grapheme_indices(true).enumerate() {
          let cell = if rtl { count - i - 1 } else { i } as f32;
          stops.push(Stop {
            start: first.start + start,
            end: first.start + start + grapheme.len(),
            left: step.mul_add(cell, left),
            right: step.mul_add(cell + 1.0, left),
            rtl,
          });
        }
      }
      stops.sort_by(|a, b| a.left.total_cmp(&b.left));
      stops
    })
  }

  pub fn hit(&self, x: f32) -> c_long {
    let stops = self.stops();
    let index = stops
      .iter()
      .find(|stop| x <= stop.right)
      .or_else(|| stops.last())
      .map_or(0, |stop| stop.hit(x));
    index as c_long
  }

  #[cfg(target_os = "linux")]
  pub fn cells(&self) -> impl Iterator<Item = (c_long, c_long, f32, f32)> + '_ {
    self.stops().iter().map(|stop| {
      (stop.start as c_long, stop.end as c_long, stop.left, stop.right)
    })
  }

  pub fn offset(&self, at: c_long) -> f32 {
    let at = (at.max(0) as usize).min(self.text.len());
    let mut fallback = 0.0;
    for stop in self.stops() {
      let x = if stop.start <= at && at < stop.end {
        stop.leading()
      } else if at == stop.end {
        stop.trailing()
      } else {
        continue;
      };
      if stop.rtl == self.rtl {
        return x;
      }
      fallback = x;
    }
    fallback
  }

  pub fn ranges(&self, start: c_long, end: c_long) -> Vec<(f32, f32)> {
    let start = start.max(0) as usize;
    let end = end.max(0) as usize;
    let mut ranges: Vec<(f32, f32)> = Vec::new();
    if end <= start {
      return ranges;
    }
    for stop in self.stops() {
      if start >= stop.end || end <= stop.start || stop.right <= stop.left {
        continue;
      }
      if let Some(last) = ranges.last_mut().filter(|last| stop.left - last.1 <= 0.01) {
        last.1 = last.1.max(stop.right);
      } else {
        ranges.push((stop.left, stop.right));
      }
    }
    ranges
  }
}
