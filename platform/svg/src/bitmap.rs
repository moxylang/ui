use crate::assets::Pixels;
use std::path::{Path, PathBuf};
#[cfg(target_os = "macos")]
use std::ffi::CStr;
#[cfg(unix)]
use std::ffi::c_char;

#[cfg(any(target_os = "linux", windows))]
pub(crate) fn resolved(path: &str) -> Option<PathBuf> {
  Some(moxywgpu::render::asset_path(Path::new(path)))
}

#[cfg(target_os = "macos")]
pub(crate) fn resolved(path: &str) -> Option<PathBuf> {
  use std::ffi::{CString, c_void};
  unsafe extern "C" {
    fn mx_image_path(path: *const c_char, context: *mut c_void,
      emit: unsafe extern "C" fn(*mut c_void, *const c_char));
  }
  unsafe extern "C" fn store(context: *mut c_void, path: *const c_char) {
    if let Ok(path) = unsafe { CStr::from_ptr(path) }.to_str() {
      unsafe { *context.cast::<Option<PathBuf>>() = Some(PathBuf::from(path)) };
    }
  }
  let path = CString::new(path).ok()?;
  let mut resolved: Option<PathBuf> = None;
  unsafe { mx_image_path(path.as_ptr(), (&mut resolved as *mut Option<PathBuf>).cast(), store) };
  resolved
}

fn premultiply(pixel: &mut [u8]) {
  let alpha = u16::from(pixel[3]);
  for channel in &mut pixel[..3] {
    *channel = ((u16::from(*channel) * alpha + 127) / 255) as u8;
  }
}

#[cfg(any(target_os = "linux", target_os = "macos"))]
pub(crate) fn decode_still(path: &Path) -> Option<Pixels> {
  use std::ffi::{CString, c_void};
  use std::os::unix::ffi::OsStrExt;
  type Emit = unsafe extern "C" fn(*mut c_void, *const u8, u32, u32, usize, u32);
  unsafe extern "C" { fn mx_decode_image(path: *const c_char, emit: Emit, context: *mut c_void); }
  unsafe extern "C" fn store(
    context: *mut c_void, data: *const u8, width: u32, height: u32, stride: usize, format: u32,
  ) {
    if data.is_null() || !(1..=4096).contains(&width) || !(1..=4096).contains(&height) { return }
    let premultiplied = format == 0x104;
    let channels = (format & 0xFF) as usize;
    if channels != 3 && channels != 4 { return }
    let row_bytes = width as usize * channels;
    if stride < row_bytes { return }
    let Some(length) = (height as usize - 1).checked_mul(stride).and_then(|n| n.checked_add(row_bytes))
    else { return };
    if length > isize::MAX as usize { return }
    let data = unsafe { std::slice::from_raw_parts(data, length) };
    let mut bytes = Vec::with_capacity(width as usize * height as usize * 4);
    for row in data.chunks(stride) {
      for pixel in row[..row_bytes].chunks_exact(channels) {
        let mut pixel = [pixel[0], pixel[1], pixel[2], *pixel.get(3).unwrap_or(&255)];
        if !premultiplied { premultiply(&mut pixel) }
        bytes.extend(pixel);
      }
    }
    unsafe { *context.cast::<Option<Pixels>>() = Some(Pixels { width, height, bytes }) };
  }
  let path = CString::new(path.as_os_str().as_bytes()).ok()?;
  let mut result: Option<Pixels> = None;
  unsafe { mx_decode_image(path.as_ptr(), store, (&mut result as *mut Option<Pixels>).cast()) };
  result
}

#[cfg(windows)]
pub(crate) fn decode_still(path: &Path) -> Option<Pixels> {
  use image::{ImageDecoder, ImageReader, Limits};
  const MAX_DECODE_BYTES: u64 = 128 * 1024 * 1024;
  let mut reader = ImageReader::open(path).ok()?.with_guessed_format().ok()?;
  let mut limits = Limits::default();
  limits.max_image_width = Some(16384);
  limits.max_image_height = Some(16384);
  limits.max_alloc = Some(MAX_DECODE_BYTES);
  reader.limits(limits);
  let mut decoder = reader.into_decoder().ok()?;
  let orientation = decoder.orientation().ok()?;
  let mut image = image::DynamicImage::from_decoder(decoder).ok()?;
  image.apply_orientation(orientation);
  if image.width() > 4096 || image.height() > 4096 {
    image = image.resize(4096, 4096, image::imageops::FilterType::Triangle);
  }
  let (width, height) = (image.width(), image.height());
  let mut bytes = image.into_rgba8().into_raw();
  for pixel in bytes.chunks_exact_mut(4) { premultiply(pixel) }
  Some(Pixels { width, height, bytes })
}

