use crate::animation::{self, Animation, FrameView};
use crate::{bitmap, svgasset};
use std::{
  ffi::{CStr, c_char, c_int, c_void},
  panic::{AssertUnwindSafe, catch_unwind},
  ptr,
  sync::Arc,
};

const MISSING: c_int = 0;
pub(crate) const LOADING: c_int = 1;
pub(crate) const READY: c_int = 2;
pub(crate) const FAILED: c_int = 3;
#[cfg(any(target_os = "linux", windows))]
pub(crate) const RESIZING: c_int = 4;

pub(crate) struct Pixels {
  pub width: u32,
  pub height: u32,
  pub bytes: Vec<u8>,
}

enum Content {
  Still(Pixels),
  Animated(Animation),
  Dimensions([f32; 2]),
}

pub struct Asset {
  id: u64,
  content: Content,
}

impl Asset {
  fn cost(&self) -> usize {
    match &self.content {
      Content::Still(frame) => frame.bytes.len(),
      Content::Animated(animation) => animation.cost(),
      Content::Dimensions(_) => 0,
    }
  }

  pub(crate) fn frame(&self, time: f64) -> Option<FrameView> {
    Some(match &self.content {
      Content::Animated(animation) => FrameView { id: self.id, ..animation.sample(time) },
      Content::Still(frame) => FrameView {
        id: self.id, index: 0, width: frame.width, height: frame.height,
        pixels: frame.bytes.as_ptr(), delay: 0.0,
      },
      Content::Dimensions(_) => return None,
    })
  }

  fn dimensions(&self) -> [f32; 2] {
    if let Content::Dimensions(size) = &self.content { return *size }
    self.frame(0.0).map_or([0.0; 2], |frame| [frame.width as f32, frame.height as f32])
  }
}

pub(crate) enum State {
  Loading,
  Ready(Arc<Asset>),
  Failed,
}

impl State {
  pub(crate) fn code(&self) -> c_int {
    match self {
      Self::Loading => LOADING,
      Self::Ready(_) => READY,
      Self::Failed => FAILED,
    }
  }
}

#[repr(i32)]
enum Kind { Bitmap, Document, Raster }

#[repr(C)]
struct CacheRequest {
  kind: Kind,
  name: *const c_char,
  source: *const c_void,
  width: u32,
  height: u32,
  fit: c_int,
  viewport: [f32; 2],
}

impl CacheRequest {
  fn bitmap(name: &CStr) -> Self {
    Self { kind: Kind::Bitmap, name: name.as_ptr(), source: ptr::null(),
      width: 0, height: 0, fit: 0, viewport: [0.0; 2] }
  }
}

#[repr(C)]
struct CacheCodec {
  decode: unsafe extern "C" fn(*const CacheRequest, u64) -> *const c_void,
  retain_source: unsafe extern "C" fn(*const c_void),
  release_source: unsafe extern "C" fn(*const c_void),
  source_parsed: unsafe extern "C" fn(*const c_void) -> c_int,
  source_is_file: unsafe extern "C" fn(*const c_void, *const c_char) -> c_int,
  source_bytes: unsafe extern "C" fn(*const c_void) -> usize,
  retain_asset: unsafe extern "C" fn(*const c_void),
  release_asset: unsafe extern "C" fn(*const c_void),
  asset_bytes: unsafe extern "C" fn(*const c_void) -> usize,
  wake: unsafe extern "C" fn(),
}

#[repr(C)]
struct CacheLookup {
  status: c_int,
  ticket: u64,
  asset: *const c_void,
}

unsafe extern "C" {
  fn mxp_wake();
  fn mx_asset_cache_lookup(request: *const CacheRequest, codec: *const CacheCodec,
    schedule: c_int, result: *mut CacheLookup);
  fn mx_asset_cache_status(name: *const c_char) -> c_int;
  fn mx_asset_cache_forget(name: *const c_char);
}

unsafe extern "C" fn decode(request: *const CacheRequest, id: u64) -> *const c_void {
  let request = unsafe { &*request };
  let content = catch_unwind(AssertUnwindSafe(|| {
    match request.kind {
      Kind::Bitmap => decode_bitmap(unsafe { CStr::from_ptr(request.name) }.to_str().ok()?),
      Kind::Document => {
        let source = unsafe { &*request.source.cast::<svgasset::Source>() };
        let size = source.tree()?.size();
        Some(Content::Dimensions([size.width(), size.height()]))
      }
      Kind::Raster => {
        let source = unsafe { &*request.source.cast::<svgasset::Source>() };
        source.raster(request.width, request.height, request.fit, request.viewport).map(Content::Still)
      }
    }
  })).ok().flatten();
  content.map_or(ptr::null(), |content| Arc::into_raw(Arc::new(Asset { id, content })).cast())
}

unsafe extern "C" fn retain_source(source: *const c_void) {
  unsafe { Arc::increment_strong_count(source.cast::<svgasset::Source>()) };
}

unsafe extern "C" fn release_source(source: *const c_void) {
  unsafe { Arc::decrement_strong_count(source.cast::<svgasset::Source>()) };
}

unsafe extern "C" fn source_parsed(source: *const c_void) -> c_int {
  c_int::from(unsafe { &*source.cast::<svgasset::Source>() }.parsed())
}

unsafe extern "C" fn source_is_file(source: *const c_void, name: *const c_char) -> c_int {
  let source = unsafe { &*source.cast::<svgasset::Source>() };
  c_int::from(!source.inline && source.name.as_bytes() == unsafe { CStr::from_ptr(name) }.to_bytes())
}

unsafe extern "C" fn source_bytes(source: *const c_void) -> usize {
  unsafe { &*source.cast::<svgasset::Source>() }.encoded_bytes()
}

unsafe extern "C" fn retain_asset(asset: *const c_void) {
  unsafe { Arc::increment_strong_count(asset.cast::<Asset>()) };
}

unsafe extern "C" fn release_asset(asset: *const c_void) {
  unsafe { Arc::decrement_strong_count(asset.cast::<Asset>()) };
}

unsafe extern "C" fn asset_bytes(asset: *const c_void) -> usize {
  unsafe { &*asset.cast::<Asset>() }.cost()
}

static CODEC: CacheCodec = CacheCodec {
  decode, retain_source, release_source, source_parsed, source_is_file, source_bytes,
  retain_asset, release_asset, asset_bytes, wake: mxp_wake,
};

fn lookup(request: &CacheRequest, schedule: bool) -> CachedAsset {
  let mut result = CacheLookup { status: MISSING, ticket: 0, asset: ptr::null() };
  unsafe { mx_asset_cache_lookup(request, &CODEC, c_int::from(schedule), &mut result) };
  let asset = if result.asset.is_null() { None } else {
    Some(unsafe { Arc::from_raw(result.asset.cast::<Asset>()) })
  };
  CachedAsset { ticket: result.ticket, status: result.status, asset }
}

fn asset_path(path: &CStr) -> Option<&str> {
  if path.is_empty() || path.to_bytes().len() > 65_536 { return None }
  path.to_str().ok()
}

pub(crate) fn request(path: &CStr) -> State {
  if asset_path(path).is_none() { return State::Failed }
  lookup(&CacheRequest::bitmap(path), true).state()
}

fn request_info(path: &CStr, vector: bool, synchronous: bool) -> State {
  let Some(name) = asset_path(path) else { return State::Failed };
  let mut key = CacheRequest::bitmap(path);
  let source;
  if vector {
    let Some(document) = svgasset::source(name, false) else { return State::Failed };
    source = document;
    key.kind = Kind::Document;
    key.source = Arc::as_ptr(&source).cast();
  }
  let found = lookup(&key, !synchronous);
  if !synchronous || found.status == READY || found.status == FAILED { return found.state() }
  let asset = if vector {
    catch_unwind(|| crate::load_file(name)).ok().flatten().map(|tree| {
      let size = tree.size();
      Arc::new(Asset { id: 0, content: Content::Dimensions([size.width(), size.height()]) })
    })
  } else {
    let decoded = unsafe { decode(&key, 0) }.cast::<Asset>();
    if decoded.is_null() { None } else { Some(unsafe { Arc::from_raw(decoded) }) }
  };
  asset.map_or(State::Failed, State::Ready)
}

fn decode_bitmap(key: &str) -> Option<Content> {
  let path = bitmap::resolved(key)?;
  if !std::fs::metadata(&path).ok()?.is_file() { return None }
  Some(if let Some(animated) = animation::decode_file(&path) {
    Content::Animated(animated)
  } else {
    Content::Still(bitmap::decode_still(&path)?)
  })
}

pub(crate) unsafe fn c_string<'a>(path: *const c_char) -> Option<&'a CStr> {
  if path.is_null() { return None }
  Some(unsafe { CStr::from_ptr(path) })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_asset_status(path: *const c_char) -> c_int {
  unsafe { c_string(path) }.filter(|path| path.to_str().is_ok())
    .map_or(MISSING, |key| unsafe { mx_asset_cache_status(key.as_ptr()) })
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_asset_load(path: *const c_char) -> c_int {
  unsafe { c_string(path) }.map_or(FAILED, |key| request(key).code())
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_asset_info(
  path: *const c_char, vector: c_int, synchronous: c_int, size: *mut [f32; 2],
) -> c_int {
  let state = unsafe { c_string(path) }.map_or(State::Failed,
    |path| request_info(path, vector != 0, synchronous != 0));
  if let Some(size) = unsafe { size.as_mut() } {
    *size = if let State::Ready(asset) = &state { asset.dimensions() } else { [0.0; 2] };
  }
  state.code()
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_asset_forget(path: *const c_char) {
  if let Some(name) = unsafe { c_string(path) }.and_then(|path| path.to_str().ok()) {
    svgasset::forget_file(name);
    unsafe { mx_asset_cache_forget(path) };
    if name.as_bytes().last_chunk::<4>().is_some_and(|ext| ext.eq_ignore_ascii_case(b".svg")) {
      crate::forget_file(name);
    }
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_asset_request(path: *const c_char, state: *mut c_int) -> *const Asset {
  let result = unsafe { c_string(path) }.map_or(State::Failed, request);
  if let Some(state) = unsafe { state.as_mut() } { *state = result.code() }
  match result { State::Ready(asset) => Arc::into_raw(asset), _ => ptr::null() }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_asset_close(asset: *const Asset) {
  if !asset.is_null() { unsafe { release_asset(asset.cast()) } }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_asset_frame(asset: *const Asset, time: f64, frame: *mut FrameView) -> c_int {
  let (Some(asset), Some(frame)) = (unsafe { asset.as_ref() }, unsafe { frame.as_mut() }) else {
    return 0;
  };
  let Some(view) = asset.frame(time) else { return 0 };
  *frame = view;
  1
}

pub(crate) struct CachedAsset {
  pub ticket: u64,
  pub status: c_int,
  pub asset: Option<Arc<Asset>>,
}

impl CachedAsset {
  fn failed() -> Self { Self { ticket: 0, status: FAILED, asset: None } }

  fn state(self) -> State {
    match (self.status, self.asset) {
      (READY, Some(asset)) => State::Ready(asset),
      (LOADING, _) => State::Loading,
      _ => State::Failed,
    }
  }
}

pub(crate) fn request_svg(
  name: &CStr, inline: bool, width: u32, height: u32, fit: i32, viewport: [f32; 2],
) -> CachedAsset {
  if !(1..=crate::MAX_EDGE).contains(&width) || !(1..=crate::MAX_EDGE).contains(&height) {
    return CachedAsset::failed();
  }
  let Some(source) = name.to_str().ok().and_then(|name| svgasset::source(name, inline)) else {
    return CachedAsset::failed();
  };
  let request = CacheRequest { kind: Kind::Raster, name: ptr::null(),
    source: Arc::as_ptr(&source).cast(), width, height, fit, viewport };
  lookup(&request, true)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_asset_request_svg(
  path: *const c_char, inline: c_int, width: u32, height: u32, fit: c_int,
  logical_width: f32, logical_height: f32, state: *mut c_int, ticket: *mut u64,
) -> *const Asset {
  let viewport = crate::svgraster::intrinsic_viewport(fit, logical_width, logical_height);
  let loaded = unsafe { c_string(path) }.map_or_else(CachedAsset::failed,
    |key| request_svg(key, inline != 0, width, height, fit, viewport));
  if let Some(state) = unsafe { state.as_mut() } { *state = loaded.status }
  if let Some(ticket) = unsafe { ticket.as_mut() } { *ticket = loaded.ticket }
  loaded.asset.map_or(ptr::null(), Arc::into_raw)
}
