use super::string;
use std::ffi::{c_char, c_long};
use unicode_segmentation::UnicodeSegmentation;

fn boundary(text: &str, byte: c_long) -> usize {
  let mut index = (byte.max(0) as usize).min(text.len());
  while !text.is_char_boundary(index) {
    index -= 1;
  }
  index
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_text_step(
  text: *const c_char,
  byte: c_long,
  direction: i32,
) -> c_long {
  let text = unsafe { string(text) };
  let at = boundary(text, byte);
  if direction < 0 {
    text[..at]
      .grapheme_indices(true)
      .next_back()
      .map_or(0, |(start, _)| start) as c_long
  } else {
    text
      .grapheme_indices(true)
      .find(|(start, _)| *start > at)
      .map_or(text.len(), |(start, _)| start) as c_long
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_text_word(
  text: *const c_char,
  byte: c_long,
  direction: i32,
) -> c_long {
  let text = unsafe { string(text) };
  let at = boundary(text, byte);
  if direction < 0 {
    text
      .unicode_word_indices()
      .take_while(|(start, _)| *start < at)
      .last()
      .map_or(0, |(start, _)| start) as c_long
  } else {
    text
      .unicode_word_indices()
      .map(|(start, word)| start + word.len())
      .find(|end| *end > at)
      .unwrap_or(text.len()) as c_long
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxt_text_segment(
  text: *const c_char,
  byte: c_long,
  word: i32,
  from: *mut c_long,
  to: *mut c_long,
) {
  let text = unsafe { string(text) };
  let at = boundary(text, byte);
  let mut starts: Box<dyn Iterator<Item = usize>> = if word != 0 {
    Box::new(text.unicode_word_indices().map(|(start, _)| start))
  } else {
    Box::new(
      text
        .split_sentence_bound_indices()
        .map(|(start, sentence)| start + sentence.len() - sentence.trim_start().len()),
    )
  };
  let mut left = 0;
  let mut right = text.len();
  while let Some(start) = starts.next() {
    if start > at {
      right = start;
      break;
    }
    left = start;
  }
  unsafe {
    from.write(left as c_long);
    to.write(right as c_long);
  }
}
