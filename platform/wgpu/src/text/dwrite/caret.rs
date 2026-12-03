use crate::text::{TextCell as Stop, TextGeometry};
use std::ffi::c_long;
use unicode_bidi::{BidiInfo, Level};
use unicode_segmentation::UnicodeSegmentation;
use windows::Win32::Graphics::DirectWrite::{
  DWRITE_CLUSTER_METRICS, DWRITE_HIT_TEST_METRICS, IDWriteTextLayout,
};

pub(super) fn utf16_boundaries(text: &str) -> Vec<(u32, usize)> {
  let mut at = 0;
  let mut result = Vec::new();
  for (byte, grapheme) in text.grapheme_indices(true) {
    result.push((at, byte));
    at += grapheme.encode_utf16().count() as u32;
  }
  result.push((at, text.len()));
  result
}

pub(super) struct Carets {
  stops: Vec<Stop>,
  length: usize,
  rtl: bool,
}

impl Carets {
  pub fn new(layout: Option<&IDWriteTextLayout>, text: &str, rtl: bool) -> Self {
    let stops = if let Some(layout) = layout {
      let boundaries = utf16_boundaries(text);
      hit_test(layout, &boundaries).unwrap_or_else(|| cluster_stops(layout, text, &boundaries, rtl))
    } else {
      Vec::new()
    };
    Self {
      stops,
      length: text.len(),
      rtl,
    }
  }

  pub fn hit(&self, x: f32) -> c_long {
    self
      .stops
      .iter()
      .find(|stop| x <= stop.right)
      .or_else(|| self.stops.last())
      .map_or(0, |stop| {
        if (x >= (stop.left + stop.right) * 0.5) == stop.rtl {
          stop.start as c_long
        } else {
          stop.end as c_long
        }
      })
  }

  pub fn offset(&self, byte: c_long) -> f32 {
    let at = (byte.max(0) as usize).min(self.length);
    let mut fallback = 0.0;
    for stop in &self.stops {
      let x = if stop.start <= at && at < stop.end {
        if stop.rtl { stop.right } else { stop.left }
      } else if at == stop.end {
        if stop.rtl { stop.left } else { stop.right }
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
    let (start, end) = (start.max(0) as usize, end.max(0) as usize);
    let mut ranges: Vec<(f32, f32)> = Vec::new();
    if end <= start {
      return ranges;
    }
    for stop in &self.stops {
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

  pub fn geometry(&self) -> TextGeometry {
    let mut cells = self.stops.clone();
    cells.sort_unstable_by_key(|cell| cell.start);
    TextGeometry {
      cells,
      end: self.offset(self.length as c_long),
    }
  }
}

fn hit_test(layout: &IDWriteTextLayout, boundaries: &[(u32, usize)]) -> Option<Vec<Stop>> {
  let mut stops = Vec::new();
  let mut index = 0;
  while index + 1 < boundaries.len() {
    let (utf16, _) = boundaries[index];
    let mut metric = DWRITE_HIT_TEST_METRICS::default();
    let (mut x, mut y) = (0.0, 0.0);
    unsafe { layout.HitTestTextPosition(utf16, false, &mut x, &mut y, &mut metric) }.ok()?;
    let end = metric.textPosition + metric.length;
    let count = boundaries[index..]
      .partition_point(|(at, _)| *at < end)
      .max(1)
      .min(boundaries.len() - index - 1);
    let rtl = metric.bidiLevel & 1 == 1;
    let step = metric.width / count as f32;
    for (slot, pair) in boundaries[index..=index + count].windows(2).enumerate() {
      let visual = (if rtl { count - slot - 1 } else { slot }) as f32;
      stops.push(Stop {
        start: pair[0].1,
        end: pair[1].1,
        left: step.mul_add(visual, metric.left),
        right: step.mul_add(visual + 1.0, metric.left),
        rtl,
      });
    }
    index += count;
  }
  stops.sort_by(|a, b| a.left.total_cmp(&b.left));
  Some(stops)
}

// Wine's DirectWrite can shape and measure clusters even when hit testing is unavailable.
fn cluster_stops(
  layout: &IDWriteTextLayout,
  text: &str,
  boundaries: &[(u32, usize)],
  rtl: bool,
) -> Vec<Stop> {
  let units = boundaries.last().map_or(0, |(units, _)| *units);
  let mut clusters = vec![DWRITE_CLUSTER_METRICS::default(); units as usize];
  let mut count = 0;
  if unsafe { layout.GetClusterMetrics(Some(&mut clusters), &mut count) }.is_err() {
    return Vec::new();
  }
  let flat = crate::text::paragraph::flatten(text);
  let base = if rtl { Level::rtl() } else { Level::ltr() };
  let bidi = BidiInfo::new(&flat, Some(base));
  let Some(para) = bidi.paragraphs.first() else {
    return Vec::new();
  };
  let levels = bidi.reordered_levels(para, para.range.clone());
  let mut widths = vec![0.0; boundaries.len() - 1];
  let levels: Vec<_> = boundaries[..widths.len()]
    .iter()
    .map(|&(_, byte)| levels[byte])
    .collect();
  let mut at = 0;
  for cluster in &clusters[..count as usize] {
    let end = at + u32::from(cluster.length);
    let first = boundaries.partition_point(|(index, _)| *index <= at) - 1;
    let last = boundaries
      .partition_point(|(index, _)| *index < end)
      .min(widths.len());
    if let Some(range) = widths
      .get_mut(first..last)
      .filter(|range| !range.is_empty())
    {
      let step = cluster.width / range.len() as f32;
      for width in range {
        *width += step;
      }
    }
    at = end;
  }
  let mut left = 0.0;
  BidiInfo::reorder_visual(&levels)
    .into_iter()
    .map(|index| {
      let right = left + widths[index];
      let stop = Stop {
        start: boundaries[index].1,
        end: boundaries[index + 1].1,
        rtl: levels[index].is_rtl(),
        left,
        right,
      };
      left = right;
      stop
    })
    .collect()
}
