use moxywgpu::render::{Canvas, SurfacePaint, TextureKey, asset_path};
use std::{
  ffi::{CString, c_char},
  path::Path,
};

use super::image::asset_texture;
use crate::assets::{self, FAILED, LOADING, READY, RESIZING};
use crate::svgraster::{intrinsic_viewport, size, visible};

#[repr(C)]
pub struct Paint {
  image: SurfacePaint,
  tinted: i32,
  tint: u32,
  transform: *const [f32; 6],
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_svg_state(
  frame: *mut Canvas, source: *const c_char, inline: i32, paint: *const Paint, ticket: *mut u64,
) -> i32 {
  let mut ticket = unsafe { ticket.as_mut() };
  if let Some(ticket) = ticket.as_deref_mut() { *ticket = 0; }
  let (Some(frame), Some(source), Some(paint)) =
    (unsafe { frame.as_mut() }, unsafe { assets::c_string(source) }, unsafe { paint.as_ref() })
  else { return FAILED; };
  let transform = unsafe { paint.transform.as_ref() };
  let SurfacePaint { rect, clip, fit, .. } = paint.image;
  let [_, _, w, h] = rect;
  if !paint.image.visible() || !visible(rect, clip, transform) { return FAILED }
  let (width, height) = size(w, h, frame.scale, transform);
  let viewport = intrinsic_viewport(fit, w, h);
  let renderer = unsafe { &mut *frame.renderer };
  let inline = inline != 0;
  let (status, image) = if let Some(ticket) = ticket {
    let raster = assets::request_svg(source, inline, width, height, fit, viewport);
    *ticket = raster.ticket;
    let Some(asset) = raster.asset else { return raster.status };
    let Some(image) = asset.frame(0.0).and_then(|frame| asset_texture(renderer, &frame)) else {
      return if raster.status == RESIZING { LOADING } else { FAILED };
    };
    (raster.status, image)
  } else {
    let Ok(source) = source.to_str() else { return FAILED };
    let Some(image) = synchronous(renderer, source, inline, width, height, fit, viewport) else {
      return FAILED;
    };
    (READY, image)
  };
  let item = paint.image.svg_instance((paint.tinted != 0).then_some(paint.tint), transform);
  renderer.append(item, Some(image));
  status
}

fn synchronous(
  renderer: &mut moxywgpu::render::Renderer, source: &str, inline: bool, width: u32, height: u32,
  fit: i32, viewport: [f32; 2],
) -> Option<std::rc::Rc<moxywgpu::render::Texture>> {
  let key = TextureKey::vector(u64::from(inline), source, width, height, fit, viewport.map(f32::to_bits));
  if let Some(texture) = renderer.sprite(&key) { return Some(texture) }
  let path;
  let source = if inline {
    source
  } else {
    path = asset_path(Path::new(source));
    path.to_str()?
  };
  let source = CString::new(source).ok()?;
  let mut pixels = vec![0; width as usize * height as usize * 4];
  if unsafe {
    crate::mx_svg_raster(source.as_ptr(), i32::from(inline), width, height, fit, viewport[0], viewport[1],
      pixels.as_mut_ptr(), pixels.len())
  } == 0 {
    return None;
  }
  let image = renderer.upload(width, height, &pixels)?;
  renderer.cache_sprite(&key, image.clone());
  Some(image)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_svg(
  frame: *mut Canvas, source: *const c_char, inline: i32,
  x: f32, y: f32, w: f32, h: f32, cx: f32, cy: f32, cw: f32, ch: f32,
  radius: f32, opacity: f32, fit: i32, tinted: i32, tint: u32, transform: *const [f32; 6],
) -> i32 {
  let paint = Paint {
    image: SurfacePaint { rect: [x, y, w, h], clip: [cx, cy, cw, ch], radius, opacity, fit,
      ..SurfacePaint::default() },
    tinted,
    tint,
    transform,
  };
  i32::from(unsafe { mxp_svg_state(frame, source, inline, &paint, std::ptr::null_mut()) } == READY)
}
