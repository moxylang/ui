use image::{
  AnimationDecoder, Frames, ImageDecoder, ImageFormat, Limits,
  codecs::{gif::GifDecoder, png::PngDecoder, webp::WebPDecoder},
};
use std::{
  collections::VecDeque,
  ffi::{CStr, c_char, c_int},
  fs::{self, File},
  io::{Cursor, Read},
  panic::catch_unwind,
  ptr,
  sync::{
    Arc, Mutex, PoisonError,
    atomic::{AtomicU64, Ordering},
  },
};

const MAX_SOURCE_BYTES: u64 = 32 * 1024 * 1024;
const MAX_FRAME_BYTES: usize = 128 * 1024 * 1024;
const MAX_FRAMES: usize = 4096;
const MAX_CACHE: usize = 32;

struct Frame {
  end: f64,
  #[cfg(not(target_family = "wasm"))]
  pixels: Vec<u8>,
  #[cfg(target_family = "wasm")]
  pixels: Arc<[u8]>,
}

pub struct Animation {
  id: u64,
  width: u32,
  height: u32,
  frames: Vec<Frame>,
}

struct CacheEntry {
  path: String,
  animation: Option<Arc<Animation>>,
  cost: usize,
}

static CACHE: Mutex<VecDeque<CacheEntry>> = Mutex::new(VecDeque::new());
static NEXT_ID: AtomicU64 = AtomicU64::new(1);

#[repr(C)]
pub struct FrameView {
  pub(crate) id: u64,
  pub(crate) index: u32,
  pub(crate) width: u32,
  pub(crate) height: u32,
  pub(crate) pixels: *const u8,
  pub(crate) delay: f64,
}

fn decode_frames(data: &[u8], format: ImageFormat) -> Option<Animation> {
  let mut limits = Limits::default();
  limits.max_image_width = Some(4096);
  limits.max_image_height = Some(4096);
  limits.max_alloc = Some(MAX_FRAME_BYTES as u64);
  let cursor = Cursor::new(data);
  let frames: Frames = match format {
    ImageFormat::Gif => {
      let mut decoder = GifDecoder::new(cursor).ok()?;
      decoder.set_limits(limits).ok()?;
      decoder.into_frames()
    }
    ImageFormat::Png => {
      let decoder = PngDecoder::with_limits(cursor, limits).ok()?;
      if !decoder.is_apng().ok()? {
        return None;
      }
      decoder.apng().ok()?.into_frames()
    }
    ImageFormat::WebP => {
      let mut decoder = WebPDecoder::new(cursor).ok()?;
      if !decoder.has_animation() {
        return None;
      }
      decoder.set_limits(limits).ok()?;
      decoder.into_frames()
    }
    _ => return None,
  };

  let mut frames_out = Vec::new();
  let mut size = (0, 0);
  let mut end = 0.0;
  for decoded in frames {
    let frame = decoded.ok()?;
    let (ms, denominator) = frame.delay().numer_denom_ms();
    let delay = if ms == 0 {
      0.1
    } else {
      f64::from(ms) / f64::from(denominator) / 1000.0
    };
    let image = frame.into_buffer();
    if frames_out.is_empty() {
      size = image.dimensions();
    }
    let mut pixels = image.into_raw();
    if pixels.len() != size.0 as usize * size.1 as usize * 4
      || frames_out.len() >= MAX_FRAMES
      || pixels.len() > MAX_FRAME_BYTES / (frames_out.len() + 1)
    {
      return None;
    }
    for rgba in pixels.chunks_exact_mut(4) {
      let alpha = u16::from(rgba[3]);
      for color in &mut rgba[..3] {
        *color = ((u16::from(*color) * alpha + 127) / 255) as u8;
      }
    }
    end += delay.max(0.01);
    frames_out.push(Frame {
      end,
      #[cfg(not(target_family = "wasm"))]
      pixels,
      #[cfg(target_family = "wasm")]
      pixels: pixels.into(),
    });
  }
  (frames_out.len() > 1).then(|| Animation {
    id: NEXT_ID.fetch_add(1, Ordering::Relaxed),
    width: size.0,
    height: size.1,
    frames: frames_out,
  })
}

pub(crate) fn decode_file(path: &std::path::Path) -> Option<Animation> {
  let metadata = fs::metadata(path).ok()?;
  if !metadata.is_file() {
    return None;
  }
  let mut file = File::open(path).ok()?;
  let mut start = [0; 12];
  file.read_exact(&mut start).ok()?;
  match image::guess_format(&start).ok() {
    Some(format @ (ImageFormat::Gif | ImageFormat::Png | ImageFormat::WebP))
      if metadata.len() <= MAX_SOURCE_BYTES =>
    {
      let mut data = start.to_vec();
      file
        .take(MAX_SOURCE_BYTES + 1 - start.len() as u64)
        .read_to_end(&mut data)
        .ok()?;
      if data.len() as u64 > MAX_SOURCE_BYTES {
        return None;
      }
      decode_frames(&data, format)
    }
    _ => None,
  }
}

fn cached(cache: &mut VecDeque<CacheEntry>, path: &str) -> Option<Option<Arc<Animation>>> {
  let index = cache.iter().position(|entry| entry.path == path)?;
  let entry = cache.remove(index)?;
  let result = entry.animation.clone();
  cache.push_front(entry);
  Some(result)
}

pub(crate) fn load(path: &str) -> Option<Arc<Animation>> {
  {
    let mut cache = CACHE.lock().unwrap_or_else(PoisonError::into_inner);
    if let Some(result) = cached(&mut cache, path) { return result }
  }
  let animation = decode_file(std::path::Path::new(path)).map(Arc::new);
  let mut cache = CACHE.lock().unwrap_or_else(PoisonError::into_inner);
  if let Some(result) = cached(&mut cache, path) { return result }
  let cost = animation
    .as_ref()
    .map_or(0, |a| a.cost());
  cache.push_front(CacheEntry {
    path: path.to_owned(),
    animation: animation.clone(),
    cost,
  });
  let mut total = 0;
  let keep = cache
    .iter()
    .take(MAX_CACHE)
    .take_while(|entry| {
      total += entry.cost;
      total <= MAX_FRAME_BYTES
    })
    .count();
  cache.truncate(keep);
  animation
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_animation_open(path: *const c_char) -> *const Animation {
  if path.is_null() {
    return ptr::null();
  }
  let Ok(path) = unsafe { CStr::from_ptr(path) }.to_str() else {
    return ptr::null();
  };
  catch_unwind(|| load(path))
    .unwrap_or(None)
    .map_or(ptr::null(), Arc::into_raw)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_animation_close(animation: *const Animation) {
  if !animation.is_null() {
    drop(unsafe { Arc::from_raw(animation) });
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_animation_frame(
  animation: *const Animation,
  seconds: f64,
  out: *mut FrameView,
) -> c_int {
  let Some(animation) = (unsafe { animation.as_ref() }) else {
    return 0;
  };
  if out.is_null() {
    return 0;
  }
  unsafe { out.write(animation.sample(seconds)) };
  1
}

impl Animation {
  #[cfg(target_family = "wasm")]
  pub(crate) fn from_bytes(data: &[u8], format: ImageFormat) -> Option<Self> {
    if data.len() as u64 > MAX_SOURCE_BYTES { return None }
    decode_frames(data, format)
  }

  #[cfg(target_family = "wasm")]
  pub(crate) fn pixels(&self, index: u32) -> Arc<[u8]> {
    self.frames[index as usize].pixels.clone()
  }

  pub(crate) fn cost(&self) -> usize {
    self.frames.iter().map(|frame| frame.pixels.len()).sum()
  }

  pub(crate) fn sample(&self, seconds: f64) -> FrameView {
    let frames = &self.frames;
    let total = frames[frames.len() - 1].end;
    let playhead = if seconds.is_finite() {
      seconds.max(0.0) % total
    } else {
      0.0
    };
    let index = frames.partition_point(|frame| frame.end <= playhead);
    let frame = &frames[index];
    FrameView {
      id: self.id,
      index: index as u32,
      width: self.width,
      height: self.height,
      pixels: frame.pixels.as_ptr(),
      delay: frame.end - playhead,
    }
  }
}
