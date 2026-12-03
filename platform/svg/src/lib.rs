use resvg::usvg;

#[cfg(windows)]
mod access;
mod animation;
mod assets;
mod bidi;
mod bitmap;
mod clipboard;
mod pngfile;
mod svgasset;
mod svgraster;
mod word;
use svgraster::raster;
#[cfg(any(target_os = "linux", windows))]
mod render;
use std::{
  collections::VecDeque,
  ffi::{CStr, c_char, c_int},
  fs::File,
  io::Read,
  panic::{AssertUnwindSafe, catch_unwind},
  slice,
  sync::{Arc, LazyLock, Mutex, PoisonError},
};

const MAX_SOURCE: usize = 8 * 1024 * 1024;
const MAX_EDGE: u32 = 4096;
const MAX_DOCUMENTS: usize = 24;
const MAX_CACHED_SOURCE: usize = 8 * 1024 * 1024;

struct Document {
  source: String,
  inline: bool,
  tree: Arc<usvg::Tree>,
  cost: usize,
}

static DOCUMENTS: Mutex<VecDeque<Document>> = Mutex::new(VecDeque::new());
static OPTIONS: LazyLock<usvg::Options> = LazyLock::new(|| {
  let mut options = usvg::Options::default();
  options.fontdb_mut().load_system_fonts();
  options.image_href_resolver.resolve_string = Box::new(|_, _| None);
  options
});

fn cached_document(documents: &mut VecDeque<Document>, source: &str, inline: bool)
  -> Option<Arc<usvg::Tree>>
{
  let index = documents
    .iter()
    .position(|d| d.inline == inline && d.source == source)?;
  let document = documents.remove(index)?;
  let tree = Arc::clone(&document.tree);
  documents.push_front(document);
  Some(tree)
}

fn parse_document(source: &str, inline: bool) -> Option<(usvg::Tree, usize)> {
  let mut file = Vec::new();
  let data = if inline {
    source
  } else {
    if !std::fs::metadata(source).ok()?.is_file() {
      return None;
    }
    File::open(source)
      .ok()?
      .take((MAX_SOURCE + 1) as u64)
      .read_to_end(&mut file)
      .ok()?;
    std::str::from_utf8(&file).ok()?
  };
  if data.len() > MAX_SOURCE {
    return None;
  }
  Some((usvg::Tree::from_str(data, &OPTIONS).ok()?, source.len().max(data.len())))
}

fn load(source: &str, inline: bool) -> Option<Arc<usvg::Tree>> {
  {
    let mut documents = DOCUMENTS.lock().unwrap_or_else(PoisonError::into_inner);
    if let Some(tree) = cached_document(&mut documents, source, inline) { return Some(tree) }
  }
  let (tree, cost) = parse_document(source, inline)?;
  let mut documents = DOCUMENTS.lock().unwrap_or_else(PoisonError::into_inner);
  if let Some(tree) = cached_document(&mut documents, source, inline) { return Some(tree) }
  let tree = Arc::new(tree);
  documents.push_front(Document {
    source: source.into(),
    inline,
    tree: Arc::clone(&tree),
    cost,
  });
  let mut cost = 0;
  let keep = documents
    .iter()
    .take(MAX_DOCUMENTS)
    .take_while(|d| {
      cost += d.cost;
      cost <= MAX_CACHED_SOURCE
    })
    .count();
  documents.truncate(keep);
  Some(tree)
}

fn load_file(path: &str) -> Option<Arc<usvg::Tree>> {
  load(bitmap::resolved(path)?.to_str()?, false)
}

fn forget_file(path: &str) {
  if let Some(path) = bitmap::resolved(path) {
    DOCUMENTS.lock().unwrap_or_else(PoisonError::into_inner)
      .retain(|document| document.inline || path.as_os_str() != document.source.as_str());
  }
}

/// Rasterizes an SVG into a caller-owned premultiplied RGBA buffer.
///
/// # Safety
/// `source` must be a valid NUL-terminated UTF-8 string. `pixels` must point to
/// `length` writable bytes and must not alias the source.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_svg_raster(
  source: *const c_char,
  inline: c_int,
  width: u32,
  height: u32,
  fit: c_int,
  logical_width: f32,
  logical_height: f32,
  pixels: *mut u8,
  length: usize,
) -> c_int {
  if source.is_null()
    || pixels.is_null()
    || width == 0
    || height == 0
    || width > MAX_EDGE
    || height > MAX_EDGE
    || length != width as usize * height as usize * 4
  {
    return 0;
  }
  let Ok(source) = unsafe { CStr::from_ptr(source) }.to_str() else {
    return 0;
  };
  if source.len() > MAX_SOURCE {
    return 0;
  }
  let bytes = unsafe { slice::from_raw_parts_mut(pixels, length) };
  let viewport = svgraster::intrinsic_viewport(fit, logical_width, logical_height);
  let rendered = catch_unwind(AssertUnwindSafe(|| {
    load(source, inline != 0)
      .is_some_and(|tree| raster(&tree, width, height, fit, viewport, bytes))
  }));
  c_int::from(rendered.unwrap_or(false))
}

#[cfg(any(target_os = "linux", windows))]
pub use moxywgpu;
