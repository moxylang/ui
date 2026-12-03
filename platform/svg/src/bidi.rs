use std::ffi::{CStr, c_char, c_int};
use unicode_bidi::InitialInfo;

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_paragraph_direction(text: *const c_char) -> c_int {
  let value = if text.is_null() {
    ""
  } else {
    unsafe { CStr::from_ptr(text) }.to_str().unwrap_or_default()
  };
  let info = InitialInfo::new(value, None);
  if info
    .paragraphs
    .first()
    .is_some_and(|para| para.level.is_rtl())
  {
    2
  } else {
    1
  }
}
