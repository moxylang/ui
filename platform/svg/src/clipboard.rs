use image::{
  ImageEncoder, ImageFormat, ImageReader, Limits,
  codecs::png::PngEncoder,
};
use std::{ffi::c_void, io::Cursor, panic::catch_unwind, slice};

const MAX_TRANSFER: usize = 64 * 1024 * 1024;
const MAX_PIXELS: usize = 4096 * 4096;
type EmitPng = extern "C" fn(*mut c_void, *const u8, usize);
type EmitPixels = extern "C" fn(*mut c_void, u32, u32, *const u8, usize);

fn valid_extent(width: u32, height: u32) -> bool {
  (1..=8192).contains(&width) && (1..=8192).contains(&height)
}

fn valid_size(width: u32, height: u32) -> bool {
  valid_extent(width, height) && width as usize * height as usize <= MAX_PIXELS
}

pub(crate) unsafe fn encode_png(
  width: u32, height: u32, stride: usize, pixels: *const u8, length: usize,
) -> Option<Vec<u8>> {
  if pixels.is_null() || !valid_extent(width, height) { return None }
  let row = width as usize * 4;
  let size = (height as usize - 1).checked_mul(stride).and_then(|n| n.checked_add(row))
    .filter(|n| *n <= length && *n <= isize::MAX as usize && stride >= row)?;
  let pixels = unsafe { slice::from_raw_parts(pixels, size) };
  catch_unwind(|| {
    let mut rgba = Vec::with_capacity(row * height as usize);
    for source in pixels.chunks(stride) {
      for pixel in source[..row].chunks_exact(4) {
        let a = u16::from(pixel[3]);
        for channel in &pixel[..3] {
          let color = if a == 0 { 0 } else { (u16::from(*channel) * 255 + a / 2) / a };
          rgba.push(color.min(255) as u8);
        }
        rgba.push(pixel[3]);
      }
    }
    let mut bytes = Vec::new();
    PngEncoder::new(&mut bytes).write_image(&rgba, width, height, image::ExtendedColorType::Rgba8)
      .ok()?;
    Some(bytes)
  }).ok().flatten()
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_clipboard_encode(
  width: u32, height: u32, stride: usize, pixels: *const u8, length: usize,
  context: *mut c_void, emit: EmitPng,
) -> i32 {
  if !valid_size(width, height) { return 0 }
  let Some(png) = (unsafe { encode_png(width, height, stride, pixels, length) }) else { return 0 };
  if png.len() > MAX_TRANSFER { return 0 }
  emit(context, png.as_ptr(), png.len());
  1
}

fn decode(encoded: &[u8], dib: bool) -> Option<image::RgbaImage> {
  use image::ImageDecoder;
  let mut limits = Limits::default();
  limits.max_image_width = Some(8192);
  limits.max_image_height = Some(8192);
  limits.max_alloc = Some((MAX_PIXELS * 4) as u64);
  if dib {
    #[cfg(windows)]
    {
      let mut decoder = image::codecs::bmp::BmpDecoder::new_without_file_header(Cursor::new(encoded))
        .ok()?;
      let (w, h) = decoder.dimensions();
      if !valid_size(w, h) { return None }
      decoder.set_limits(limits).ok()?;
      return Some(image::DynamicImage::from_decoder(decoder).ok()?.into_rgba8());
    }
    #[cfg(not(windows))]
    return None;
  }
  let mut reader = ImageReader::with_format(Cursor::new(encoded), ImageFormat::Png);
  reader.limits(limits);
  let decoder = reader.into_decoder().ok()?;
  let (w, h) = decoder.dimensions();
  if !valid_size(w, h) { return None }
  Some(image::DynamicImage::from_decoder(decoder).ok()?.into_rgba8())
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_clipboard_decode(
  bytes: *const u8, length: usize, dib: i32, context: *mut c_void, emit: EmitPixels,
) -> i32 {
  if bytes.is_null() || !(1..=MAX_TRANSFER).contains(&length) { return 0 }
  let encoded = unsafe { slice::from_raw_parts(bytes, length) };
  let Some(mut image) = catch_unwind(|| decode(encoded, dib != 0)).ok().flatten() else { return 0 };
  let (width, height) = image.dimensions();
  for pixel in image.as_mut().chunks_exact_mut(4) {
    let a = u16::from(pixel[3]);
    for channel in &mut pixel[..3] {
      *channel = ((u16::from(*channel) * a + 127) / 255) as u8;
    }
  }
  emit(context, width, height, image.as_ptr(), image.len());
  1
}
