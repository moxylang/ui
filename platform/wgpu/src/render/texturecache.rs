use std::{ffi::c_void, marker::PhantomData, ptr::NonNull};

#[repr(C)]
pub struct TextureKey<'a> {
  name: *const u8,
  length: usize,
  source: u64,
  kind: u32,
  width: u32,
  height: u32,
  mode: u32,
  viewport: [u32; 2],
  borrowed: PhantomData<&'a str>,
}

impl<'a> TextureKey<'a> {
  fn new(kind: u32, source: u64, name: &'a str) -> Self {
    Self { name: name.as_ptr(), length: name.len(), source, kind, width: 0, height: 0,
      mode: 0, viewport: [0; 2], borrowed: PhantomData }
  }

  #[cfg(not(target_family = "wasm"))]
  pub fn image(path: &'a str) -> Self { Self::new(0, 0, path) }

  pub fn asset(source: u64, frame: u32) -> Self {
    Self { mode: frame, ..Self::new(1, source, "") }
  }

  #[cfg(not(target_family = "wasm"))]
  pub fn animation(source: u64, frame: u32) -> Self {
    Self { mode: frame, ..Self::new(2, source, "") }
  }

  pub fn vector(source: u64, name: &'a str, width: u32, height: u32, fit: i32, viewport: [u32; 2]) -> Self {
    Self { width, height, mode: fit as u32, viewport, ..Self::new(3, source, name) }
  }

  #[cfg(not(target_family = "wasm"))]
  pub(super) fn name_cost(&self) -> u64 { self.length as u64 }
}

unsafe extern "C" {
  fn mx_texture_cache_new(release: unsafe extern "C" fn(*const c_void)) -> *mut c_void;
  fn mx_texture_cache_free(cache: *mut c_void);
  fn mx_texture_cache_get(cache: *mut c_void, key: *const TextureKey<'_>) -> *const c_void;
  fn mx_texture_cache_insert(cache: *mut c_void, key: *const TextureKey<'_>, value: *const c_void,
    cost: u64) -> bool;
  fn mx_texture_cache_trim(cache: *mut c_void, count: usize, bytes: u64);
  #[cfg(not(target_family = "wasm"))]
  fn mx_texture_cache_count(cache: *const c_void) -> usize;
  #[cfg(not(target_family = "wasm"))]
  fn mx_texture_cache_clear(cache: *mut c_void);
  #[cfg(target_family = "wasm")]
  fn mx_texture_cache_visit(cache: *const c_void, context: *mut c_void,
    emit: unsafe extern "C" fn(*mut c_void, *const c_void));
}

pub(super) struct TextureCache<T> {
  raw: NonNull<c_void>,
  value: PhantomData<T>,
}

impl<T> TextureCache<T> {
  pub fn new(release: unsafe extern "C" fn(*const c_void)) -> Option<Self> {
    let raw = NonNull::new(unsafe { mx_texture_cache_new(release) })?;
    Some(Self { raw, value: PhantomData })
  }

  pub fn get(&mut self, key: &TextureKey<'_>) -> Option<&T> {
    unsafe { mx_texture_cache_get(self.raw.as_ptr(), key).cast::<T>().as_ref() }
  }

  // On success the cache owns one reference and releases it using the supplied callback.
  pub unsafe fn insert(&mut self, key: &TextureKey<'_>, value: *const T, cost: u64) -> bool {
    unsafe { mx_texture_cache_insert(self.raw.as_ptr(), key, value.cast(), cost) }
  }

  pub fn trim(&mut self, count: usize, bytes: u64) {
    unsafe { mx_texture_cache_trim(self.raw.as_ptr(), count, bytes) }
  }

  #[cfg(not(target_family = "wasm"))]
  pub fn len(&self) -> usize { unsafe { mx_texture_cache_count(self.raw.as_ptr()) } }

  #[cfg(not(target_family = "wasm"))]
  pub fn clear(&mut self) { unsafe { mx_texture_cache_clear(self.raw.as_ptr()) } }

  #[cfg(target_family = "wasm")]
  pub fn visit<F: FnMut(&T)>(&self, mut emit: F) {
    unsafe extern "C" fn visit<T, F: FnMut(&T)>(context: *mut c_void, value: *const c_void) {
      unsafe { (&mut *context.cast::<F>())(&*value.cast::<T>()) };
    }
    unsafe { mx_texture_cache_visit(self.raw.as_ptr(), (&mut emit as *mut F).cast(), visit::<T, F>) };
  }
}

impl<T> Drop for TextureCache<T> {
  fn drop(&mut self) { unsafe { mx_texture_cache_free(self.raw.as_ptr()) } }
}
