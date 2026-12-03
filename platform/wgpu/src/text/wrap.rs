use unicode_linebreak::linebreaks;
use unicode_segmentation::{GraphemeCursor, UnicodeSegmentation};

pub(super) fn grapheme_boundary(text: &str, byte: usize) -> bool {
  text.is_char_boundary(byte)
    && GraphemeCursor::new(byte, text.len(), true)
      .is_boundary(text, 0)
      .unwrap_or(false)
}

pub(super) fn visible_end(text: &str, start: usize, end: usize) -> usize {
  let visible = text[start..end].trim_end_matches(|ch: char| {
    ch.is_whitespace() && !matches!(ch, '\u{00a0}' | '\u{2007}' | '\u{202f}')
  });
  start + visible.len()
}

pub(super) fn logical_breaks(text: &str, mut fits: impl FnMut(usize, usize) -> bool) -> Vec<usize> {
  let mut ends = Vec::new();
  let mut start = 0;
  let mut last = 0;
  for (end, _) in linebreaks(text).filter(|(end, _)| grapheme_boundary(text, *end)) {
    if fits(start, end) {
      last = end;
      continue;
    }
    if last > start {
      ends.push(last);
      start = last;
      if fits(start, end) {
        last = end;
        continue;
      }
    }

    let segment_start = start;
    for (offset, grapheme) in text[segment_start..end].grapheme_indices(true) {
      let next = segment_start + offset + grapheme.len();
      if last > start && !fits(start, next) {
        ends.push(last);
        start = last;
      }
      last = next;
    }
  }
  if last > start {
    ends.push(last);
  }
  ends
}
