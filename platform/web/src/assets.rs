use super::texture::Pixels;
use super::texturecache::TextureKey;
use super::surfacecache::rgba_size;
use super::{
  Canvas,
  animation::Animation,
  instance::SurfacePaint,
  svgraster::{intrinsic_viewport, raster, size},
};
use image::{DynamicImage, ImageDecoder, ImageReader, Limits};
use resvg::usvg;
use std::{
  ffi::{c_char, c_void},
  io::Cursor,
  ptr,
  slice,
  sync::{Arc, LazyLock, Mutex},
};

const READY: i32 = 2;
const FAILED: i32 = 3;
const MAX_SVG_BYTES: usize = 8 * 1024 * 1024;
const MAX_DECODED_BYTES: usize = 128 * 1024 * 1024;

enum Asset {
  Still(Pixels),
  Animated(Animation),
  Vector(usvg::Tree),
}

static SVG_OPTIONS: LazyLock<Mutex<usvg::Options<'static>>> = LazyLock::new(|| {
  let mut options = usvg::Options::default();
  options.image_href_resolver.resolve_string = Box::new(|_, _| None);
  Mutex::new(options)
});

#[repr(C)]
struct AssetLookup {
  status: i32,
  id: u32,
  asset: *const c_void,
}

unsafe extern "C" {
  fn mxw_lookup_asset(name: *const c_char, inline_data: i32, result: *mut AssetLookup);
}

fn lookup(name: *const c_char, inline_data: i32) -> (u32, i32, Option<Arc<Asset>>) {
  let mut result = AssetLookup { status: FAILED, id: 0, asset: ptr::null() };
  unsafe { mxw_lookup_asset(name, inline_data, &mut result) };
  let asset = if result.asset.is_null() {
    None
  } else {
    Some(unsafe { Arc::from_raw(result.asset.cast::<Asset>()) })
  };
  (result.id, result.status, asset)
}

fn vector(bytes: &[u8]) -> Option<Asset> {
  if bytes.len() > MAX_SVG_BYTES {
    return None;
  }
  let options = SVG_OPTIONS.lock().unwrap();
  usvg::Tree::from_str(std::str::from_utf8(bytes).ok()?, &options)
    .ok()
    .map(Asset::Vector)
}

fn bitmap(data: &[u8]) -> Option<Asset> {
  let format = image::guess_format(data).ok()?;
  if let Some(animation) = Animation::from_bytes(data, format) {
    return Some(Asset::Animated(animation));
  }
  let mut reader = ImageReader::with_format(Cursor::new(data), format);
  let mut limits = Limits::default();
  limits.max_image_width = Some(4096);
  limits.max_image_height = Some(4096);
  limits.max_alloc = Some(MAX_DECODED_BYTES as u64);
  reader.limits(limits);
  let mut decoder = reader.into_decoder().ok()?;
  let orientation = decoder.orientation().ok()?;
  let mut image = DynamicImage::from_decoder(decoder).ok()?;
  image.apply_orientation(orientation);
  let rgba = image.into_rgba8();
  let (width, height) = rgba.dimensions();
  let mut bytes = rgba.into_raw();
  for pixel in bytes.chunks_exact_mut(4) {
    let alpha = u16::from(pixel[3]);
    for channel in &mut pixel[..3] {
      *channel = ((u16::from(*channel) * alpha + 127) / 255) as u8;
    }
  }
  Some(Asset::Still(Pixels {
    width,
    height,
    rgba: bytes.into(),
  }))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxw_decode_asset(
  is_vector: i32, bytes: *const u8, length: usize, cost: *mut usize,
) -> *const c_void {
  let Some(cost) = (unsafe { cost.as_mut() }) else { return ptr::null() };
  *cost = 0;
  if bytes.is_null() || length == 0 || length > isize::MAX as usize {
    return ptr::null();
  }
  let data = unsafe { slice::from_raw_parts(bytes, length) };
  let decoded = if is_vector != 0 { vector(data) } else { bitmap(data) };
  let Some(asset) = decoded else { return ptr::null() };
  *cost = match &asset {
    Asset::Still(pixels) => pixels.rgba.len(),
    Asset::Animated(animation) => animation.cost(),
    Asset::Vector(_) => length,
  };
  Arc::into_raw(Arc::new(asset)).cast()
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxw_asset_retain(asset: *const c_void) {
  unsafe { Arc::increment_strong_count(asset.cast::<Asset>()) };
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxw_asset_release(asset: *const c_void) {
  unsafe { Arc::decrement_strong_count(asset.cast::<Asset>()) };
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxw_asset_dimensions(asset: *const c_void, size: *mut [f32; 2]) {
  let (Some(asset), Some(size)) = (unsafe { asset.cast::<Asset>().as_ref() }, unsafe { size.as_mut() })
  else { return; };
  *size = match asset {
    Asset::Still(pixels) => [pixels.width as f32, pixels.height as f32],
    Asset::Animated(animation) => {
      let frame = animation.sample(0.0);
      [frame.width as f32, frame.height as f32]
    }
    Asset::Vector(tree) => [tree.size().width(), tree.size().height()],
  };
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxw_svg_font_data(bytes: *const u8, length: usize) {
  if bytes.is_null() || length == 0 {
    return;
  }
  SVG_OPTIONS
    .lock()
    .unwrap()
    .fontdb_mut()
    .load_font_data(unsafe { slice::from_raw_parts(bytes, length) }.to_vec());
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_image_cached(
  frame: *mut Canvas,
  path: *const c_char,
  paint: *const SurfacePaint,
  time: f64,
  delay: *mut f64,
) -> i32 {
  let mut delay = unsafe { delay.as_mut() };
  if let Some(delay) = delay.as_deref_mut() {
    *delay = 0.0;
  }
  let (Some(frame), Some(paint)) = (unsafe { frame.as_mut() }, unsafe { paint.as_ref() })
  else { return FAILED; };
  if !paint.visible() {
    return FAILED;
  }
  let (id, status, asset) = lookup(path, 0);
  let Some(asset) = asset else { return status };
  let renderer = unsafe { &mut *frame.renderer };
  let (index, width, height, next, animated) = match &*asset {
    Asset::Still(pixels) => (0, pixels.width, pixels.height, 0.0, None),
    Asset::Animated(animation) => {
      let frame = animation.sample(time);
      (
        frame.index,
        frame.width,
        frame.height,
        frame.delay,
        Some(animation),
      )
    }
    Asset::Vector(_) => return FAILED,
  };
  let Some(texture) = renderer
    .textures
    .sprite(&TextureKey::asset(u64::from(id), index), || {
      let rgba = if let Some(animation) = animated {
        animation.pixels(index)
      } else if let Asset::Still(pixels) = &*asset {
        pixels.rgba.clone()
      } else {
        return None;
      };
      Some(Pixels {
        width,
        height,
        rgba,
      })
    })
  else {
    return FAILED;
  };
  if let Some(delay) = delay {
    *delay = next;
  }
  renderer.append(paint.instance(width, height), Some(texture));
  READY
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_image(
  frame: *mut Canvas,
  path: *const c_char,
  paint: *const SurfacePaint,
  time: f64,
  delay: *mut f64,
) -> i32 {
  (unsafe { mxp_image_cached(frame, path, paint, time, delay) } == READY).into()
}

#[repr(C)]
pub struct SvgPaint {
  image: SurfacePaint,
  tinted: i32,
  tint: u32,
  transform: *const [f32; 6],
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_svg_state(
  frame: *mut Canvas,
  source: *const c_char,
  is_inline: i32,
  paint: *const SvgPaint,
  ticket: *mut u64,
) -> i32 {
  let (Some(frame), Some(paint)) = (unsafe { frame.as_mut() }, unsafe { paint.as_ref() })
  else { return FAILED; };
  let mut ticket = unsafe { ticket.as_mut() };
  if let Some(ticket) = ticket.as_deref_mut() {
    *ticket = 0;
  }
  if !paint.image.visible() {
    return FAILED;
  }
  let transform = unsafe { paint.transform.as_ref() };
  let (id, status, asset) = lookup(source, is_inline);
  if is_inline == 0 {
    if let Some(ticket) = ticket { *ticket = u64::from(id); }
  }
  let Some(asset) = asset else { return status };
  let Asset::Vector(tree) = &*asset else {
    return FAILED;
  };
  let [_, _, w, h] = paint.image.rect;
  let (width, height) = size(w, h, frame.scale, transform);
  let fit = paint.image.fit;
  let viewport = intrinsic_viewport(fit, w, h);
  let renderer = unsafe { &mut *frame.renderer };
  let Some(texture) = renderer.textures.sprite(
    &TextureKey::vector(u64::from(id), "", width, height, fit, viewport.map(f32::to_bits)),
    || {
      let mut bytes = vec![0; width as usize * height as usize * 4];
      raster(tree, width, height, fit, viewport, &mut bytes).then(|| Pixels {
        width,
        height,
        rgba: bytes.into(),
      })
    },
  ) else {
    return FAILED;
  };
  let item = paint.image.svg_instance((paint.tinted != 0).then_some(paint.tint), transform);
  renderer.append(item, Some(texture));
  READY
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_surface_rgba(
  frame: *mut Canvas,
  id: u64,
  revision: u64,
  pixels: *const u8,
  length: usize,
  width: i32,
  height: i32,
  stride: i32,
  paint: *const SurfacePaint,
) -> i32 {
  let (Some(frame), Some(paint)) = (unsafe { frame.as_mut() }, unsafe { paint.as_ref() }) else {
    return 0;
  };
  if !paint.visible() || id == 0 || pixels.is_null() {
    return 0;
  }
  let Some(size) = rgba_size(width, height, stride, length) else { return 0; };
  let row_bytes = width as usize * 4;
  let stride = stride as usize;
  let renderer = unsafe { &mut *frame.renderer };
  let Some(texture) = renderer
    .textures
    .surface(id, revision, width as u32, height as u32, || {
      let source = unsafe { slice::from_raw_parts(pixels, size) };
      let mut bytes = Vec::with_capacity(row_bytes * height as usize);
      for row in source.chunks(stride) {
        bytes.extend_from_slice(&row[..row_bytes]);
      }
      bytes.into()
    }) else { return 0; };
  renderer.append(paint.instance(width as u32, height as u32), Some(texture));
  1
}
