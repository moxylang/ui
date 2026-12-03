use std::ffi::c_void;
use std::{ptr, slice};

unsafe extern "C" {
  fn mx_layers_new() -> *mut c_void;
  fn mx_layers_free(layers: *mut c_void);
  fn mx_layers_reset(layers: *mut c_void);
  fn mx_layers_active(layers: *const c_void) -> bool;
  fn mx_layers_begin(layers: *mut c_void);
  fn mx_layers_record(
    layers: *mut c_void, rect: *const f32, clip: *const f32, params: *const f32, texture: u64,
  );
  fn mx_layers_end(layers: *mut c_void, indices: *mut *const usize) -> usize;
  fn mx_scene_can_batch(prior: u64, incoming: u64, prior_lcd: bool, incoming_lcd: bool) -> bool;
}

pub(crate) fn can_batch(prior: u64, incoming: u64, prior_lcd: bool, incoming_lcd: bool) -> bool {
  unsafe { mx_scene_can_batch(prior, incoming, prior_lcd, incoming_lcd) }
}

pub(crate) struct Layers {
  raw: *mut c_void,
  indices: *const usize,
  count: usize,
}

impl Layers {
  pub(crate) fn new() -> Option<Self> {
    let raw = unsafe { mx_layers_new() };
    (!raw.is_null()).then_some(Self { raw, indices: ptr::null(), count: 0 })
  }

  pub(crate) fn active(&self) -> bool {
    unsafe { mx_layers_active(self.raw) }
  }

  pub(crate) fn reset(&mut self) {
    self.count = 0;
    unsafe { mx_layers_reset(self.raw) }
  }

  pub(crate) fn begin(&mut self) {
    self.count = 0;
    unsafe { mx_layers_begin(self.raw) }
  }

  pub(crate) fn record(&mut self, rect: [f32; 4], clip: [f32; 4], params: [f32; 4], texture: u64) {
    unsafe { mx_layers_record(self.raw, rect.as_ptr(), clip.as_ptr(), params.as_ptr(), texture) }
  }

  pub(crate) fn end(&mut self) -> bool {
    self.count = unsafe { mx_layers_end(self.raw, &mut self.indices) };
    self.count != 0
  }

  pub(crate) fn order(&self) -> &[usize] {
    if self.count == 0 { &[] } else { unsafe { slice::from_raw_parts(self.indices, self.count) } }
  }
}

impl Drop for Layers {
  fn drop(&mut self) {
    unsafe { mx_layers_free(self.raw) }
  }
}
