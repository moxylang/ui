use super::{Style, Wrap, shape::Shaped, string, style, valid_size, with_text};
use std::ffi::{c_char, c_long, c_void};

pub struct Rich {
  text: String,
  spans: Vec<(usize, Style)>,
  direction: Option<bool>,
  shaped: Option<(u64, Shaped)>,
}

impl Rich {
  pub(super) fn shape(&mut self) -> Option<&Shaped> {
    if self.text.is_empty() {
      return None;
    }
    with_text(|system| {
      if self
        .shaped
        .as_ref()
        .is_none_or(|(revision, _)| *revision != system.revision)
      {
        let line = Shaped::directed(
          &self.text,
          &self.spans,
          &mut system.fonts,
          Wrap::None,
          None,
          self.direction,
        );
        self.shaped = Some((system.revision, line));
      }
    });
    self.shaped.as_ref().map(|(_, line)| line)
  }
}

#[unsafe(no_mangle)]
pub extern "C" fn mxp_rich_new() -> *mut Rich {
  Box::into_raw(Box::new(Rich {
    text: String::new(),
    spans: Vec::new(),
    direction: None,
    shaped: None,
  }))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_rich_direction(line: *mut Rich, direction: i32) {
  let Some(line) = (unsafe { line.as_mut() }) else {
    return;
  };
  let direction = match direction {
    1 => Some(false),
    2 => Some(true),
    _ => None,
  };
  if line.direction != direction {
    line.direction = direction;
    line.shaped = None;
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_rich_add(
  line: *mut Rich,
  text: *const c_char,
  size: f32,
  font: i32,
  color: u32,
  effects: i32,
  family: *const c_char,
  weight: i32,
  slant: i32,
  fallbacks: *const c_char,
  features: *const c_char,
) {
  let Some(line) = (unsafe { line.as_mut() }) else {
    return;
  };
  let text = unsafe { string(text) };
  if text.is_empty() || !valid_size(size) {
    return;
  }
  line.text.push_str(text);
  line.spans.push((
    line.text.len(),
    Style {
      size,
      font,
      weight,
      slant,
      effects,
      color: Some(color),
      family: unsafe { string(family) }.to_owned(),
      fallbacks: unsafe { string(fallbacks) }.to_owned(),
      features: style::features(unsafe { string(features) }),
    },
  ));
  line.shaped = None;
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_rich_size(
  line: *mut Rich,
  width: *mut f32,
  height: *mut f32,
  baseline: *mut f32,
) {
  let Some(shape) = (unsafe { line.as_mut() }).and_then(Rich::shape) else {
    return;
  };
  unsafe {
    width.write(shape.width());
    height.write(shape.height().ceil());
    if !baseline.is_null() {
      baseline.write(shape.baseline());
    }
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_rich_wrap(
  line: *mut Rich,
  width: f32,
  emit: extern "C" fn(*mut c_void, c_long),
  context: *mut c_void,
) {
  let Some(line) = (unsafe { line.as_ref() }) else {
    return;
  };
  if line.text.is_empty() {
    return;
  }
  let breaks = with_text(|system| {
    Shaped::wrap_breaks(
      &line.text,
      &line.spans,
      &mut system.fonts,
      width.max(0.0),
      line.direction,
    )
  });
  for end in breaks {
    emit(context, end as c_long);
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_rich_hit(line: *mut Rich, x: f32) -> c_long {
  (unsafe { line.as_mut() })
    .and_then(Rich::shape)
    .map_or(0, |line| line.hit(x))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_rich_offset(line: *mut Rich, byte: c_long) -> f32 {
  (unsafe { line.as_mut() })
    .and_then(Rich::shape)
    .map_or(0.0, |line| line.offset(byte))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_rich_ranges(
  line: *mut Rich,
  start: c_long,
  end: c_long,
  emit: extern "C" fn(*mut c_void, f32, f32),
  context: *mut c_void,
) {
  let Some(shape) = (unsafe { line.as_mut() }).and_then(Rich::shape) else {
    return;
  };
  for (left, right) in shape.ranges(start, end) {
    emit(context, left, right);
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_rich_free(line: *mut Rich) {
  if !line.is_null() {
    drop(unsafe { Box::from_raw(line) });
  }
}
