use crate::clipboard::encode_png;
use std::{
  ffi::{CStr, c_char},
  fs::{self, OpenOptions},
  io::{self, ErrorKind, Write},
  path::Path,
  sync::atomic::{AtomicU64, Ordering},
};

static NEXT_FILE: AtomicU64 = AtomicU64::new(0);

fn write_png(path: &Path, bytes: &[u8]) -> io::Result<()> {
  match fs::symlink_metadata(path) {
    Ok(metadata) if metadata.is_file() => {},
    Ok(_) => return Err(ErrorKind::InvalidInput.into()),
    Err(error) if error.kind() == ErrorKind::NotFound => {},
    Err(error) => return Err(error),
  }
  for _ in 0..16 {
    let serial = NEXT_FILE.fetch_add(1, Ordering::Relaxed);
    let staged = path.with_file_name(format!(".moxy-png-{}-{serial}", std::process::id()));
    if staged == path { continue }
    let mut file = match OpenOptions::new().write(true).create_new(true).open(&staged) {
      Ok(file) => file,
      Err(error) if error.kind() == ErrorKind::AlreadyExists => continue,
      Err(error) => return Err(error),
    };
    let written = file.write_all(bytes).and_then(|()| file.sync_all());
    drop(file);
    let result = written.and_then(|()| fs::rename(&staged, path));
    if result.is_err() { let _ = fs::remove_file(staged); }
    return result;
  }
  Err(ErrorKind::AlreadyExists.into())
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_write_surface_png(
  path: *const c_char, width: u32, height: u32, stride: usize,
  pixels: *const u8, length: usize,
) -> i32 {
  if path.is_null() { return 0 }
  let Ok(path) = (unsafe { CStr::from_ptr(path) }).to_str() else { return 0 };
  let path = Path::new(path);
  if path.file_name().is_none() { return 0 }
  let Some(bytes) = (unsafe { encode_png(width, height, stride, pixels, length) }) else { return 0 };
  i32::from(write_png(path, &bytes).is_ok())
}
