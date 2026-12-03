use std::{ffi::c_void, marker::PhantomData, ptr::NonNull};

#[cfg(not(target_family = "wasm"))]
const POLICY: i32 = 1; // MX_SURFACE_FIXED_SIZE
#[cfg(target_family = "wasm")]
const POLICY: i32 = 2; // MX_SURFACE_RESIZABLE

unsafe extern "C" {
  fn mx_surface_rgba_size(width: i32, height: i32, stride: i32, length: usize) -> usize;
  fn mx_surface_cache_new(policy: i32, release: unsafe extern "C" fn(*const c_void)) -> *mut c_void;
  fn mx_surface_cache_free(cache: *mut c_void);
  fn mx_surface_cache_begin(cache: *mut c_void);
  fn mx_surface_cache_select(cache: *mut c_void, source: u64, revision: u64, width: u32,
    height: u32, update: *mut bool) -> *const c_void;
  fn mx_surface_cache_store(cache: *mut c_void, source: u64, revision: u64, width: u32,
    height: u32, texture: *const c_void) -> bool;
  #[cfg(target_family = "wasm")]
  fn mx_surface_cache_visit(cache: *const c_void, context: *mut c_void,
    emit: unsafe extern "C" fn(*mut c_void, *const c_void, u32));
}

pub fn rgba_size(width: i32, height: i32, stride: i32, length: usize) -> Option<usize> {
  let size = unsafe { mx_surface_rgba_size(width, height, stride, length) };
  (size != 0).then_some(size)
}

pub(super) enum SurfaceAccess<T> {
  Cached(*const T),
  Update(*const T),
  Create,
}

pub(super) struct SurfaceCache<T> {
  raw: NonNull<c_void>,
  value: PhantomData<T>,
}

impl<T> SurfaceCache<T> {
  pub fn new(release: unsafe extern "C" fn(*const c_void)) -> Option<Self> {
    let raw = NonNull::new(unsafe { mx_surface_cache_new(POLICY, release) })?;
    Some(Self { raw, value: PhantomData })
  }

  pub fn begin(&mut self) {
    unsafe { mx_surface_cache_begin(self.raw.as_ptr()) };
  }

  pub fn select(&mut self, source: u64, revision: u64, width: u32, height: u32) -> SurfaceAccess<T> {
    let mut update = false;
    let texture = unsafe {
      mx_surface_cache_select(self.raw.as_ptr(), source, revision, width, height, &mut update)
    }.cast::<T>();
    if texture.is_null() { SurfaceAccess::Create }
    else if update { SurfaceAccess::Update(texture) }
    else { SurfaceAccess::Cached(texture) }
  }

  // A new texture transfers one reference on success. Null commits the selected in-place update.
  pub unsafe fn store(&mut self, source: u64, revision: u64, width: u32, height: u32,
    texture: *const T) -> bool {
    unsafe { mx_surface_cache_store(self.raw.as_ptr(), source, revision, width, height, texture.cast()) }
  }

  #[cfg(target_family = "wasm")]
  pub fn visit<F: FnMut(&T, u32)>(&self, mut emit: F) {
    unsafe extern "C" fn visit<T, F: FnMut(&T, u32)>(
      context: *mut c_void, texture: *const c_void, upload: u32,
    ) {
      unsafe { (&mut *context.cast::<F>())(&*texture.cast::<T>(), upload) };
    }
    unsafe { mx_surface_cache_visit(self.raw.as_ptr(), (&mut emit as *mut F).cast(), visit::<T, F>) };
  }
}

impl<T> Drop for SurfaceCache<T> {
  fn drop(&mut self) { unsafe { mx_surface_cache_free(self.raw.as_ptr()) } }
}
