use super::Instance;
#[cfg(not(windows))]
use cosmic_text::{SwashContent, SwashImage};
use std::{ffi::c_void, mem::MaybeUninit, ptr::NonNull};
#[cfg(not(windows))]
use swash::scale::Source;

pub const SIDE: u32 = 1024;

#[repr(u32)]
#[derive(Clone, Copy, Eq, PartialEq)]
pub(crate) enum GlyphKind { Mask = 1, Color = 5, Lcd = 12 }

pub struct GlyphBitmap {
  pub pixels: Vec<u8>,
  pub left: i32,
  pub top: i32,
  pub width: u32,
  pub height: u32,
  pub(crate) kind: GlyphKind,
}

#[repr(C)]
struct Raster {
  pixels: *const u8,
  length: usize,
  stride: usize,
  left: i32,
  top: i32,
  width: u32,
  height: u32,
  kind: u32,
  padded: bool,
}

#[repr(C)]
pub struct Page {
  pub pixels: *const u8,
  pub channels: u32,
  pub revision: u32,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct Placement {
  left: i32,
  top: i32,
  x: u32,
  y: u32,
  width: u32,
  height: u32,
  pub page: u32,
  kind: u32,
}

const _: () = assert!(std::mem::size_of::<Placement>() == 32);

unsafe extern "C" {
  fn mx_glyph_atlas_new(keep_pixels: bool) -> *mut c_void;
  fn mx_glyph_atlas_free(atlas: *mut c_void);
  fn mx_glyph_atlas_reset(atlas: *mut c_void);
  fn mx_glyph_atlas_needs_reset(atlas: *const c_void, glyphs: usize) -> bool;
  fn mx_glyph_atlas_page(atlas: *const c_void, page: u32, output: *mut Page) -> bool;
  fn mx_glyph_atlas_insert(atlas: *mut c_void, raster: *const Raster, output: *mut Placement) -> bool;
  fn mx_glyph_premultiply(pixels: *mut u8, count: usize);
  fn mx_scene_glyph(
    output: *mut Instance, glyph: *const Placement, x: f64, y: f64, scale: f32,
    snap_x: bool, snap_y: bool, clip: *const f32, rgba: u32, opacity: f32,
  ) -> bool;
}

pub(crate) fn premultiply(pixels: &mut [u8]) {
  unsafe { mx_glyph_premultiply(pixels.as_mut_ptr(), pixels.len()); }
}

impl GlyphBitmap {
  #[cfg(not(windows))]
  pub fn from_swash(mut bitmap: SwashImage) -> Self {
    let kind = match bitmap.content {
      SwashContent::Mask => GlyphKind::Mask,
      SwashContent::Color => GlyphKind::Color,
      SwashContent::SubpixelMask => GlyphKind::Lcd,
    };
    if kind == GlyphKind::Color && matches!(bitmap.source, Source::ColorBitmap(_)) {
      premultiply(&mut bitmap.data);
    }
    let place = bitmap.placement;
    Self {
      pixels: bitmap.data,
      left: place.left,
      top: place.top,
      width: place.width,
      height: place.height,
      kind,
    }
  }
}

pub struct GlyphAtlas(NonNull<c_void>);

impl GlyphAtlas {
  pub fn new() -> Option<Self> {
    NonNull::new(unsafe { mx_glyph_atlas_new(true) }).map(Self)
  }

  pub fn needs_reset(&self, glyphs: usize) -> bool {
    unsafe { mx_glyph_atlas_needs_reset(self.0.as_ptr(), glyphs) }
  }

  pub fn reset(&mut self) {
    unsafe { mx_glyph_atlas_reset(self.0.as_ptr()); }
  }

  pub fn page(&self, index: u32) -> Option<Page> {
    let mut page = MaybeUninit::uninit();
    unsafe {
      mx_glyph_atlas_page(self.0.as_ptr(), index, page.as_mut_ptr()).then(|| page.assume_init())
    }
  }

  pub fn insert(&mut self, bitmap: &GlyphBitmap) -> Option<Placement> {
    let channels = if bitmap.kind == GlyphKind::Mask { 1 } else { 4 };
    let stride = (bitmap.width as usize).checked_mul(channels)?;
    if stride.checked_mul(bitmap.height as usize)? != bitmap.pixels.len() { return None; }
    let raster = Raster {
      pixels: bitmap.pixels.as_ptr(),
      length: bitmap.pixels.len(),
      stride,
      left: bitmap.left,
      top: bitmap.top,
      width: bitmap.width,
      height: bitmap.height,
      kind: bitmap.kind as u32,
      padded: false,
    };
    let mut placement = MaybeUninit::uninit();
    unsafe {
      mx_glyph_atlas_insert(self.0.as_ptr(), &raster, placement.as_mut_ptr())
        .then(|| placement.assume_init())
    }
  }
}

impl Drop for GlyphAtlas {
  fn drop(&mut self) {
    unsafe { mx_glyph_atlas_free(self.0.as_ptr()); }
  }
}

impl Placement {
  pub fn instance(
    self,
    position: [i32; 2],
    scale: f32,
    clip: [f32; 4],
    rgba: u32,
    opacity: f32,
  ) -> Option<Instance> {
    let mut item = MaybeUninit::uninit();
    unsafe {
      mx_scene_glyph(item.as_mut_ptr(), &self, position[0].into(), position[1].into(), scale,
        false, false, clip.as_ptr(), rgba, opacity).then(|| item.assume_init())
    }
  }
}
