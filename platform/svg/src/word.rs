use std::ffi::{CStr, c_char, c_long};
use unicode_segmentation::UnicodeSegmentation;

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_word_at(
  text: *const c_char,
  byte: c_long,
  from: *mut c_long,
  to: *mut c_long,
) {
  let text = if text.is_null() {
    ""
  } else {
    unsafe { CStr::from_ptr(text) }.to_str().unwrap_or("")
  };
  let at = (byte.max(0) as usize).min(text.len().saturating_sub(1));
  let (start, end) = text
    .split_word_bound_indices()
    .find(|(start, part)| at < start + part.len())
    .map_or((at, at), |(start, part)| (start, start + part.len()));
  unsafe {
    from.write(start as c_long);
    to.write(end as c_long);
  }
}
