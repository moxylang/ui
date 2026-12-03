use super::{Style, font, string, valid_size, with_text};
use std::ffi::{c_char, c_long, c_void};
#[cfg(not(target_family = "wasm"))]
use std::ffi::OsStr;
#[cfg(unix)]
use std::os::unix::ffi::OsStrExt;
use std::sync::Arc;

fn register(bytes: Vec<u8>) -> i32 {
  with_text(|system| {
    if system.registered.iter().any(|known| **known == bytes) {
      return 1;
    }
    let bytes = Arc::new(bytes);
    if !font::register(&mut system.fonts, &bytes) {
      return 0;
    }
    system.registered.push(bytes);
    system.revision += 1;
    system.lines.clear();
    system.line_count = 0;
    2
  })
}

#[unsafe(no_mangle)]
#[cfg(not(target_family = "wasm"))]
pub unsafe extern "C" fn mxp_font_file(path: *const c_char) -> i32 {
  if path.is_null() {
    return 0;
  }
  let name = unsafe { std::ffi::CStr::from_ptr(path) };
  #[cfg(unix)]
  let path = OsStr::from_bytes(name.to_bytes());
  #[cfg(windows)]
  let Ok(path) = name.to_str().map(OsStr::new) else {
    return 0;
  };
  if path.is_empty() {
    return 0;
  }
  std::fs::read(crate::render::asset_path(std::path::Path::new(path))).map_or(0, register)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_font_data(data: *const u8, length: c_long) -> i32 {
  if data.is_null() || length <= 0 {
    return 0;
  }
  register(unsafe { std::slice::from_raw_parts(data, length as usize) }.to_vec())
}

#[unsafe(no_mangle)]
pub extern "C" fn mxp_font_families(
  emit: extern "C" fn(*mut c_void, *const c_char),
  context: *mut c_void,
) {
  let names = with_text(|system| font::families(&system.fonts));
  for name in names {
    emit(context, name.as_ptr());
  }
}

#[repr(C)]
pub(super) struct FontMetrics {
  pub ascent: f32,
  pub descent: f32,
  pub leading: f32,
  pub cap_height: f32,
  pub x_height: f32,
  pub units_per_em: i32,
}

#[repr(C)]
#[derive(Default)]
pub(in crate::text) struct GlyphMetrics {
  pub id: u32,
  pub advance: f32,
  pub ink: [f32; 4],
}

type EmitFamily = extern "C" fn(*mut c_void, *const c_char);

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_font_resolve(
  font: i32,
  family: *const c_char,
  weight: i32,
  slant: i32,
  fallbacks: *const c_char,
  emit: Option<EmitFamily>,
  context: *mut c_void,
) -> u64 {
  let style = Style {
    font,
    weight,
    slant,
    family: unsafe { string(family) }.to_owned(),
    fallbacks: unsafe { string(fallbacks) }.to_owned(),
    ..Style::default()
  };
  let resolved = with_text(|system| {
    let face = font::resolve(&mut system.fonts, &style)?;
    let name = face.family.clone();
    let index = system.resolved.iter().position(|known| known == &face);
    let index = index.unwrap_or_else(|| {
      let index = system.resolved.len();
      system.resolved.push(face);
      index
    });
    Some((index as u64 + 1, name))
  });
  let Some((id, name)) = resolved else { return 0 };
  if let Some(emit) = emit {
    emit(context, name.as_ptr());
  }
  id
}

fn face_index(id: u64) -> Option<usize> {
  usize::try_from(id.checked_sub(1)?).ok()
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_resolved_font_metrics(id: u64, size: f32, output: *mut FontMetrics) {
  if !valid_size(size) || output.is_null() {
    return;
  }
  let Some(index) = face_index(id) else { return };
  let metrics = with_text(|system| {
    system
      .resolved
      .get(index)
      .and_then(|face| face.metrics(size))
  });
  if let Some(metrics) = metrics {
    unsafe { output.write(metrics) };
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_glyph_for_char(
  id: u64,
  scalar: u32,
  size: f32,
  output: *mut GlyphMetrics,
) {
  if !valid_size(size) || output.is_null() {
    return;
  }
  let (Some(index), Some(scalar)) = (face_index(id), char::from_u32(scalar)) else {
    return;
  };
  let glyph = with_text(|system| {
    system
      .resolved
      .get(index)
      .and_then(|face| face.glyph(scalar, size))
  });
  if let Some(glyph) = glyph {
    unsafe { output.write(glyph) };
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_font_metrics(
  size: f32,
  font: i32,
  family: *const c_char,
  weight: i32,
  slant: i32,
  fallbacks: *const c_char,
  output: *mut FontMetrics,
) {
  if !valid_size(size) || output.is_null() {
    return;
  }
  let style = Style {
    font,
    size,
    weight,
    slant,
    family: unsafe { string(family) }.to_owned(),
    fallbacks: unsafe { string(fallbacks) }.to_owned(),
    ..Style::default()
  };
  if let Some(metrics) = with_text(|system| font::metrics(&mut system.fonts, &style)) {
    unsafe { output.write(metrics) };
  }
}
