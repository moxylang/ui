#[cfg(windows)]
#[path = "dwrite/mod.rs"]
mod dwrite;
#[cfg(not(windows))]
mod face;
#[cfg(windows)]
use dwrite::{font, image, shape};
#[cfg(not(windows))]
mod font;
mod glyph;
#[cfg(not(windows))]
mod lcd;
mod paint;
mod paragraph;
mod registry;
mod rich;
mod segment;
#[cfg(not(windows))]
mod shape;
mod style;
#[cfg(not(windows))]
mod wrap;

#[cfg(not(windows))]
use cosmic_text::SwashCache;
use shape::Shaped;
use std::collections::HashMap;
use std::ffi::{CStr, c_char, c_long};
use std::sync::{Arc, Mutex, OnceLock};
use style::Style;

struct Text {
  fonts: font::System,
  resolved: Vec<font::ResolvedFace>,
  revision: u64,
  lines: HashMap<(u32, i32), HashMap<String, Arc<Shaped>>>,
  line_count: usize,
  #[cfg(not(windows))]
  swash: SwashCache,
  #[cfg(not(windows))]
  lcd_scaler: swash::scale::ScaleContext,
  registered: Vec<Arc<Vec<u8>>>,
}

#[derive(Clone, Copy)]
enum Wrap {
  None,
  Word,
  WordOrGlyph,
}

#[cfg(not(windows))]
#[derive(Clone, Copy, Eq, Hash, PartialEq)]
pub(crate) struct GlyphKey {
  shape: cosmic_text::CacheKey,
  lcd: bool,
}
#[cfg(windows)]
pub(crate) use image::GlyphKey;

#[cfg(windows)]
pub(crate) fn supports_lcd() -> bool {
  static SUPPORT: OnceLock<bool> = OnceLock::new();
  *SUPPORT.get_or_init(|| {
    let Some(sample) = regular("HA", 27.0, 0) else { return false; };
    with_text(|text| image::supports_lcd(text, &sample))
  })
}

#[cfg(windows)]
#[derive(Clone, Copy)]
pub struct TextCell {
  pub start: usize,
  pub end: usize,
  pub left: f32,
  pub right: f32,
  pub rtl: bool,
}

#[cfg(windows)]
#[derive(Default)]
pub struct TextGeometry {
  pub cells: Vec<TextCell>,
  pub end: f32,
}

#[cfg(windows)]
pub fn text_geometry(text: &str, size: f32, font: i32) -> TextGeometry {
  regular(text, size, font).map_or_else(TextGeometry::default, |line| line.geometry())
}

#[cfg(windows)]
/// `line` must point to a live rich line returned by `mxp_rich_new`.
pub unsafe fn rich_text_geometry(line: *mut std::ffi::c_void) -> TextGeometry {
  unsafe { line.cast::<rich::Rich>().as_mut() }
    .and_then(rich::Rich::shape)
    .map_or_else(TextGeometry::default, Shaped::geometry)
}

#[cfg(target_os = "linux")]
#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxt_access_cells(
  text: *const c_char,
  shape: *mut rich::Rich,
  context: *mut std::ffi::c_void,
  emit: extern "C" fn(*mut std::ffi::c_void, c_long, c_long, f32, f32),
) {
  let fallback;
  let line = if let Some(shape) = unsafe { shape.as_mut() } {
    shape.shape()
  } else {
    fallback = regular(unsafe { string(text) }, 14.0, 0);
    fallback.as_deref()
  };
  if let Some(line) = line {
    for (from, to, left, right) in line.cells() {
      emit(context, from, to, left, right);
    }
  }
}

static TEXT: OnceLock<Mutex<Text>> = OnceLock::new();

fn with_text<T>(f: impl FnOnce(&mut Text) -> T) -> T {
  let mut text = TEXT
    .get_or_init(|| {
      Mutex::new(Text {
        fonts: font::system(),
        resolved: Vec::new(),
        revision: 0,
        lines: HashMap::new(),
        line_count: 0,
        #[cfg(not(windows))]
        swash: SwashCache::new(),
        #[cfg(not(windows))]
        lcd_scaler: swash::scale::ScaleContext::new(),
        registered: Vec::new(),
      })
    })
    .lock()
    .unwrap_or_else(|poison| poison.into_inner());
  f(&mut text)
}

fn regular(text: &str, size: f32, font: i32) -> Option<Arc<Shaped>> {
  if text.is_empty() || !valid_size(size) {
    return None;
  }
  Some(with_text(|system| {
    let key = (size.to_bits(), font);
    if let Some(line) = system.lines.get(&key).and_then(|lines| lines.get(text)) {
      return Arc::clone(line);
    }
    let style = Style {
      size,
      font,
      ..Style::default()
    };
    let line = Arc::new(Shaped::new(
      text,
      &[(text.len(), style)],
      &mut system.fonts,
      Wrap::None,
      None,
    ));
    if system.line_count >= 512 {
      system.lines.clear();
      system.line_count = 0;
    }
    system
      .lines
      .entry(key)
      .or_default()
      .insert(text.to_owned(), Arc::clone(&line));
    system.line_count += 1;
    line
  }))
}

#[unsafe(no_mangle)]
pub extern "C" fn mxt_reset() {
  if TEXT.get().is_some() {
    with_text(|system| {
      system.lines.clear();
      system.line_count = 0;
    });
  }
}

fn valid_size(size: f32) -> bool {
  size > 0.0 && size <= 8192.0
}

unsafe fn string<'a>(pointer: *const c_char) -> &'a str {
  if pointer.is_null() {
    return "";
  }
  unsafe { CStr::from_ptr(pointer) }
    .to_str()
    .unwrap_or_default()
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_text_width(text: *const c_char, size: f32, font: i32) -> f32 {
  regular(unsafe { string(text) }, size, font).map_or(0.0, |line| line.width())
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_text_height(text: *const c_char, size: f32, font: i32) -> f32 {
  regular(unsafe { string(text) }, size, font).map_or(0.0, |line| line.height())
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_text_baseline(text: *const c_char, size: f32, font: i32) -> f32 {
  regular(unsafe { string(text) }, size, font).map_or(-1.0, |line| line.baseline())
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_text_hit(text: *const c_char, size: f32, font: i32, x: f32) -> c_long {
  regular(unsafe { string(text) }, size, font).map_or(0, |line| line.hit(x))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_text_offset(
  text: *const c_char,
  size: f32,
  font: i32,
  byte: c_long,
) -> f32 {
  regular(unsafe { string(text) }, size, font).map_or(0.0, |line| line.offset(byte))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_text_break(
  text: *const c_char,
  size: f32,
  font: i32,
  width: f32,
) -> c_long {
  let text = unsafe { string(text) };
  if text.is_empty() || !valid_size(size) || width.is_nan() || width <= 0.0 {
    return 0;
  }
  let style = Style {
    size,
    font,
    ..Style::default()
  };
  with_text(|system| {
    Shaped::wrap_breaks(text, &[(text.len(), style)], &mut system.fonts, width, None)
      .into_iter()
      .next()
      .unwrap_or(text.len()) as c_long
  })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_text_min_width(text: *const c_char, size: f32, font: i32) -> f32 {
  let text = unsafe { string(text) };
  if text.is_empty() || !valid_size(size) {
    return 0.0;
  }
  let style = Style {
    size,
    font,
    ..Style::default()
  };
  with_text(|system| {
    Shaped::new(
      text,
      &[(text.len(), style)],
      &mut system.fonts,
      Wrap::Word,
      Some(0.0),
    )
    .min_width()
  })
}
