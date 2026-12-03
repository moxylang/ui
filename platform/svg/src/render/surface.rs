use moxywgpu::render::{Canvas, SurfacePaint, surface_rgba_size};
use std::ffi::c_void;

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_surface_rgba(
  frame: *mut Canvas, id: u64, revision: u64, pixels: *const u8, length: usize,
  width: i32, height: i32, stride: i32, style: *const SurfacePaint,
) -> i32 {
  let (Some(frame), Some(style)) = (unsafe { frame.as_mut() }, unsafe { style.as_ref() }) else {
    return 0;
  };
  if pixels.is_null() || id == 0 || !style.visible() {
    return 0;
  }
  let Some(required) = surface_rgba_size(width, height, stride, length) else { return 0; };
  let pixels = unsafe { std::slice::from_raw_parts(pixels, required) };
  let renderer = unsafe { &mut *frame.renderer };
  let Some(image) = renderer.surface_texture(
    id, revision, width as u32, height as u32, stride as u32, pixels,
  ) else {
    return 0;
  };
  renderer.append(style.instance(image.width, image.height), Some(image));
  1
}

#[unsafe(no_mangle)]
pub extern "C" fn mxp_surface_corevideo(
  _frame: *mut Canvas, _buffer: *mut c_void, _style: *const SurfacePaint,
) -> i32 {
  0
}
