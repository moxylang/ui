use crate::render::{GlyphBitmap, GlyphKind, premultiply};
use image::{ImageFormat, ImageReader, Limits, RgbaImage, imageops::FilterType};
use std::ffi::c_void;
use std::io::Cursor;
use ttf_parser::{GlyphId, RasterImageFormat, cbdt, cblc};
use windows::Win32::Graphics::DirectWrite::*;
use windows::core::BOOL;

struct Table<'a> {
  face: &'a IDWriteFontFace,
  context: *mut c_void,
  data: *const u8,
  length: u32,
}

impl<'a> Table<'a> {
  fn new(face: &'a IDWriteFontFace, tag: [u8; 4]) -> Option<Self> {
    let mut context = std::ptr::null_mut();
    let mut data = std::ptr::null_mut();
    let mut length = 0;
    let mut exists = BOOL(0);
    unsafe {
      face.TryGetFontTable(
        u32::from_le_bytes(tag),
        &mut data,
        &mut length,
        &mut context,
        &mut exists,
      )
    }
    .ok()?;
    exists.as_bool().then_some(Self {
      face,
      context,
      data: data.cast(),
      length,
    })
  }

  fn bytes(&self) -> &[u8] {
    if self.data.is_null() || self.length == 0 {
      return &[];
    }
    unsafe { std::slice::from_raw_parts(self.data, self.length as usize) }
  }
}

impl Drop for Table<'_> {
  fn drop(&mut self) {
    unsafe { self.face.ReleaseFontTable(self.context) };
  }
}

pub(super) fn bitmap_font(face: &IDWriteFontFace) -> bool {
  Table::new(face, *b"CBDT").is_some()
}

pub(super) fn bitmap_advance(face: &IDWriteFontFace, size: f32) -> Option<f32> {
  if !bitmap_font(face)
    || [*b"glyf", *b"CFF ", *b"CFF2"]
      .iter()
      .any(|tag| Table::new(face, *tag).is_some())
  {
    return None;
  }
  let hhea = Table::new(face, *b"hhea")?;
  // hhea.advanceWidthMax is the font’s widest design advance.
  let advance = u16::from_be_bytes(hhea.bytes().get(10..12)?.try_into().ok()?);
  let mut metrics = DWRITE_FONT_METRICS::default();
  unsafe { face.GetMetrics(&mut metrics) };
  let em = metrics.designUnitsPerEm;
  (em != 0 && advance != 0).then(|| size * f32::from(advance) / f32::from(em))
}

pub(super) fn glyph(
  face: &IDWriteFontFace,
  id: u16,
  pixels_per_em: f32,
  x: f32,
  y: f32,
) -> Option<GlyphBitmap> {
  let locations = Table::new(face, *b"CBLC")?;
  let data = Table::new(face, *b"CBDT")?;
  let image = cbdt::Table::parse(cblc::Table::parse(locations.bytes())?, data.bytes())?
    .get(GlyphId(id), pixels_per_em.ceil() as u16)?;
  if image.pixels_per_em == 0 {
    return None;
  }
  let pixels = match image.format {
    RasterImageFormat::PNG => {
      let mut reader = ImageReader::with_format(Cursor::new(image.data), ImageFormat::Png);
      let mut limits = Limits::default();
      limits.max_image_width = Some(2048);
      limits.max_image_height = Some(2048);
      limits.max_alloc = Some(32 * 1024 * 1024);
      reader.limits(limits);
      let mut pixels = reader.decode().ok()?.to_rgba8();
      premultiply(pixels.as_mut());
      pixels
    }
    RasterImageFormat::BitmapPremulBgra32 => {
      let mut pixels =
        RgbaImage::from_raw(image.width.into(), image.height.into(), image.data.to_vec())?;
      for pixel in pixels.pixels_mut() {
        pixel.0.swap(0, 2);
      }
      pixels
    }
    _ => return None,
  };
  let scale = pixels_per_em / f32::from(image.pixels_per_em);
  let width = (pixels.width() as f32 * scale).round() as u32;
  let height = (pixels.height() as f32 * scale).round() as u32;
  if !(1..=1022).contains(&width) || !(1..=1022).contains(&height) {
    return None;
  }
  let left = (f32::from(image.x) * scale + x).round() as i32;
  let top = ((f32::from(image.y) + pixels.height() as f32) * scale - y).round() as i32;
  let pixels = image::imageops::resize(&pixels, width, height, FilterType::Triangle).into_raw();
  Some(GlyphBitmap {
    pixels,
    left,
    top,
    width,
    height,
    kind: GlyphKind::Color,
  })
}
