mod image;
mod surface;
mod svg;

use moxywgpu::{
  mxg_acquire, mxg_frame_free, mxg_free, mxg_new, mxg_offscreen, mxg_readback, mxg_target_free,
  render::{Canvas, mx_begin_frame, mx_render, mx_renderer_free, mx_renderer_new},
};
use std::{
  ffi::{CStr, c_char, c_void},
  path::Path,
};

fn read_string<'a>(value: *const c_char) -> Option<&'a str> {
  if value.is_null() {
    return None;
  }
  unsafe { CStr::from_ptr(value) }.to_str().ok()
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_snapshot(
  file: *const c_char,
  width: i32,
  height: i32,
  draw: Option<extern "C" fn(i32, *mut c_void, f32, f32, f64)>,
) -> i32 {
  let (Some(path), Some(draw)) = (read_string(file), draw) else {
    return 0;
  };
  if path.is_empty() || !(1..=8192).contains(&width) || !(1..=8192).contains(&height) {
    return 0;
  }

  let gpu = mxg_new();
  let target = mxg_offscreen(unsafe { &*gpu }, width as u32, height as u32);
  if target.is_null() {
    unsafe { mxg_free(gpu) };
    return 0;
  }
  let renderer = mx_renderer_new(unsafe { &*gpu }, unsafe { &*target });
  let saved = if renderer.is_null() {
    false
  } else {
    let frame = mxg_acquire(
      unsafe { &*gpu },
      unsafe { &mut *target },
      width as u32,
      height as u32,
    );
    let saved = if frame.is_null() {
      false
    } else {
      let mut canvas = Canvas {
        renderer,
        scale: 1.0,
        lcd: false,
      };
      mx_begin_frame(unsafe { &mut *renderer });
      draw(
        0,
        (&mut canvas as *mut Canvas).cast(),
        width as f32,
        height as f32,
        0.0,
      );
      let painted = mx_render(
        unsafe { &mut *renderer },
        unsafe { &mut *frame },
        width as f32,
        height as f32,
        0.0,
      );
      unsafe { mxg_frame_free(frame) };
      if painted {
        let mut pixels = vec![0; width as usize * height as usize * 4];
        (unsafe { mxg_readback(&*gpu, &*target, pixels.as_mut_ptr()) })
          && save_png(Path::new(path), width as u32, height as u32, &mut pixels)
      } else {
        false
      }
    };
    unsafe { mx_renderer_free(renderer) };
    saved
  };
  unsafe {
    mxg_target_free(target);
    mxg_free(gpu);
  }
  i32::from(saved)
}

fn save_png(path: &Path, width: u32, height: u32, pixels: &mut [u8]) -> bool {
  for pixel in pixels.chunks_exact_mut(4) {
    let alpha = u16::from(pixel[3]);
    if alpha != 0 && alpha != 255 {
      for channel in &mut pixel[..3] {
        *channel = ((u16::from(*channel) * 255 + alpha / 2) / alpha).min(255) as u8;
      }
    }
  }
  ::image::save_buffer_with_format(
    path,
    pixels,
    width,
    height,
    ::image::ColorType::Rgba8,
    ::image::ImageFormat::Png,
  )
  .is_ok()
}
