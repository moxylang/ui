use moxywgpu::render::{Canvas, Renderer, SurfacePaint, Texture, TextureKey, asset_path};
use std::{ffi::c_char, path::Path, rc::Rc};

use super::read_string;

fn animation(renderer: &mut Renderer, path: &Path, time: f64) -> Option<(Rc<Texture>, f64)> {
  let animation = crate::animation::load(path.to_str()?)?;
  let frame = animation.sample(time);
  let key = TextureKey::animation(frame.id, frame.index);
  let image = if let Some(image) = renderer.sprite(&key) {
    image
  } else {
    let pixels = unsafe {
      std::slice::from_raw_parts(
        frame.pixels,
        frame.width as usize * frame.height as usize * 4,
      )
    };
    let image = renderer.upload(frame.width, frame.height, pixels)?;
    renderer.cache_sprite(&key, image.clone());
    image
  };
  Some((image, frame.delay))
}

fn still(renderer: &Renderer, path: &Path) -> Option<Rc<Texture>> {
  let frame = crate::bitmap::decode_still(path)?;
  renderer.upload(frame.width, frame.height, &frame.bytes)
}

fn image(
  renderer: &mut Renderer,
  source: &str,
  time: f64,
  still: impl FnOnce(&Renderer, &Path) -> Option<Rc<Texture>>,
) -> Option<(Rc<Texture>, f64)> {
  if let Some(image) = renderer.image(source) {
    return Some((image, 0.0));
  }
  let resolved = asset_path(Path::new(source));
  if let Some(frame) = animation(renderer, &resolved, time) {
    return Some(frame);
  }
  let image = still(renderer, &resolved)?;
  renderer.cache_image(source, image.clone());
  Some((image, 0.0))
}

#[cfg_attr(windows, unsafe(no_mangle))]
#[cfg_attr(target_os = "linux", unsafe(export_name = "mxr_image"))]
pub unsafe extern "C" fn mxp_image(
  frame: *mut Canvas,
  path: *const c_char,
  style: *const SurfacePaint,
  time: f64,
  delay: *mut f64,
) -> i32 {
  let mut delay = unsafe { delay.as_mut() };
  if let Some(delay) = delay.as_deref_mut() {
    *delay = 0.0;
  }
  let (Some(frame), Some(path), Some(style)) =
    (unsafe { frame.as_mut() }, read_string(path), unsafe { style.as_ref() })
  else { return 0 };
  if !style.visible() { return 0 }
  let renderer = unsafe { &mut *frame.renderer };
  let Some((image, next)) = image(renderer, path, time, still) else {
    return 0;
  };
  if let Some(delay) = delay {
    *delay = next;
  }
  renderer.append(style.instance(image.width, image.height), Some(image));
  1
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_image_cached(
  frame: *mut Canvas,
  path: *const c_char,
  style: *const SurfacePaint,
  time: f64,
  delay: *mut f64,
) -> i32 {
  use crate::assets::{self, FAILED, READY, State};
  let mut delay = unsafe { delay.as_mut() };
  if let Some(delay) = delay.as_deref_mut() { *delay = 0.0 }
  let (Some(frame), Some(path), Some(style)) =
    (unsafe { frame.as_mut() }, unsafe { assets::c_string(path) }, unsafe { style.as_ref() })
  else { return FAILED };
  if !style.visible() { return FAILED }
  let state = assets::request(path);
  let State::Ready(asset) = state else { return state.code() };
  let Some(decoded) = asset.frame(time) else { return FAILED };
  let renderer = unsafe { &mut *frame.renderer };
  let Some(texture) = asset_texture(renderer, &decoded) else { return FAILED };
  if let Some(delay) = delay { *delay = decoded.delay }
  renderer.append(style.instance(texture.width, texture.height), Some(texture));
  READY
}

pub(super) fn asset_texture(
  renderer: &mut Renderer, decoded: &crate::animation::FrameView,
) -> Option<Rc<Texture>> {
  let key = TextureKey::asset(decoded.id, decoded.index);
  if let Some(texture) = renderer.sprite(&key) { return Some(texture) }
  let bytes = unsafe {
    std::slice::from_raw_parts(decoded.pixels, decoded.width as usize * decoded.height as usize * 4)
  };
  let texture = renderer.upload(decoded.width, decoded.height, bytes)?;
  renderer.cache_sprite(&key, Rc::clone(&texture));
  Some(texture)
}

