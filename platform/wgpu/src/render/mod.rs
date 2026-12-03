mod atlas;
mod glyph_atlas;
mod instance;
mod shape;
mod surfacecache;
mod texturecache;

use crate::Gpu;
use crate::layers::{Layers, can_batch};
use crate::scene::{AtlasTexture, Batch, Scene, mxg_draw, mxg_texture, mxg_texture_write, write_texture};
use crate::target::{Frame, Target};
use crate::text::GlyphKey;
use atlas::GlyphTexture;
use glyph_atlas::GlyphAtlas;
pub(crate) use glyph_atlas::Placement as Glyph;
#[cfg(windows)]
pub(crate) use glyph_atlas::{GlyphBitmap, GlyphKind, premultiply};
use std::collections::HashMap;
use std::ffi::c_void;
use std::rc::Rc;
use surfacecache::{SurfaceAccess, SurfaceCache};
use texturecache::TextureCache;

pub use instance::{Instance, SurfacePaint, color};
pub use surfacecache::rgba_size as surface_rgba_size;
pub use texturecache::TextureKey;

pub struct Texture {
  handle: Box<AtlasTexture>,
  pub width: u32,
  pub height: u32,
}

struct Draw {
  start: u32,
  count: u32,
  lcd: bool,
  texture: Rc<Texture>,
}

fn image_cost(image: &Texture) -> u64 {
  u64::from(image.width) * u64::from(image.height) * 4
}

unsafe extern "C" fn release_cached_texture(image: *const c_void) {
  unsafe { Rc::decrement_strong_count(image.cast::<Texture>()) };
}

unsafe fn clone_cached_texture(image: *const Texture) -> Rc<Texture> {
  unsafe {
    Rc::increment_strong_count(image);
    Rc::from_raw(image)
  }
}

fn cached_texture(cache: &mut TextureCache<Texture>, key: &TextureKey<'_>) -> Option<Rc<Texture>> {
  Some(unsafe { clone_cached_texture(cache.get(key)?) })
}

fn cache_texture(cache: &mut TextureCache<Texture>, key: &TextureKey<'_>, image: Rc<Texture>) {
  let cost = image_cost(&image) + key.name_cost();
  let image = Rc::into_raw(image);
  if !unsafe { cache.insert(key, image, cost) } {
    unsafe { Rc::decrement_strong_count(image) };
  }
}

pub struct Renderer {
  // the platform frees the renderer and its target before releasing the GPU
  gpu: *const Gpu,
  scene: Scene,
  lcd_supported: bool,
  blank: Rc<Texture>,
  items: Vec<Instance>,
  layers: Layers,
  layer_items: Vec<(Instance, Option<Rc<Texture>>)>,
  edges: Vec<[f32; 4]>,
  path_budget: usize,
  draws: Vec<Draw>,
  batches: Vec<Batch>,
  atlas: GlyphAtlas,
  glyph_textures: Vec<Option<GlyphTexture>>,
  pub(crate) glyphs: HashMap<GlyphKey, Option<Glyph>>,
  images: TextureCache<Texture>,
  sprites: TextureCache<Texture>,
  surfaces: SurfaceCache<Texture>,
}

#[repr(C)]
pub struct Canvas {
  pub renderer: *mut Renderer,
  pub scale: f32,
  pub lcd: bool,
}

impl Canvas {
  pub(crate) fn select_lcd(&mut self, requested: bool) {
    self.lcd = requested && unsafe { &*self.renderer }.lcd_supported;
  }
}

fn texture(gpu: &Gpu, width: u32, height: u32, channels: u32) -> Option<Rc<Texture>> {
  let handle = mxg_texture(gpu, width, height, channels);
  if handle.is_null() {
    return None;
  }
  Some(Rc::new(Texture {
    handle: unsafe { Box::from_raw(handle) },
    width,
    height,
  }))
}

impl Renderer {
  fn gpu(&self) -> &Gpu {
    unsafe { &*self.gpu }
  }

  pub fn upload(&self, width: u32, height: u32, pixels: &[u8]) -> Option<Rc<Texture>> {
    if pixels.len() != width as usize * height as usize * 4 {
      return None;
    }
    let image = texture(self.gpu(), width, height, 4)?;
    unsafe { mxg_texture_write(self.gpu(), &image.handle, pixels.as_ptr()) };
    Some(image)
  }

  pub fn surface_texture(
    &mut self, id: u64, revision: u64, width: u32, height: u32, stride: u32, pixels: &[u8],
  ) -> Option<Rc<Texture>> {
    let (image, reference) = match self.surfaces.select(id, revision, width, height) {
      SurfaceAccess::Cached(image) => return Some(unsafe { clone_cached_texture(image) }),
      SurfaceAccess::Update(image) => (unsafe { clone_cached_texture(image) }, std::ptr::null()),
      SurfaceAccess::Create => {
        let image = texture(self.gpu(), width, height, 4)?;
        let reference = Rc::into_raw(Rc::clone(&image));
        (image, reference)
      }
    };
    write_texture(self.gpu(), &image.handle, pixels, stride);
    if !unsafe { self.surfaces.store(id, revision, width, height, reference) } && !reference.is_null() {
      unsafe { release_cached_texture(reference.cast()) };
    }
    Some(image)
  }

  pub fn image(&mut self, source: &str) -> Option<Rc<Texture>> {
    cached_texture(&mut self.images, &TextureKey::image(source))
  }

  pub fn cache_image(&mut self, source: &str, image: Rc<Texture>) {
    cache_texture(&mut self.images, &TextureKey::image(source), image);
  }

  pub fn sprite(&mut self, key: &TextureKey<'_>) -> Option<Rc<Texture>> {
    cached_texture(&mut self.sprites, key)
  }

  pub fn cache_sprite(&mut self, key: &TextureKey<'_>, image: Rc<Texture>) {
    cache_texture(&mut self.sprites, key, image);
  }

  pub fn append(&mut self, item: Instance, image: Option<Rc<Texture>>) {
    if self.layers.active() {
      let texture = image.as_ref().map_or(0, |image| Rc::as_ptr(image) as usize as u64);
      self.layers.record(item.rect, item.clip, item.params, texture);
      self.layer_items.push((item, image));
      return;
    }
    self.append_ordered(item, image);
  }

  pub(crate) fn begin_layer(&mut self) { self.layers.begin(); }

  pub(crate) fn end_layer(&mut self) {
    if !self.layers.end() {
      return;
    }
    for i in 0..self.layers.order().len() {
      let (item, image) = &mut self.layer_items[self.layers.order()[i]];
      let (item, image) = (*item, image.take());
      self.append_ordered(item, image);
    }
    self.layer_items.clear();
  }

  fn append_ordered(&mut self, item: Instance, image: Option<Rc<Texture>>) {
    let lcd = item.is_lcd();
    let incoming = image.as_ref().map_or(0, |texture| Rc::as_ptr(texture) as usize as u64);
    if let Some(last) = self.draws.last_mut() {
      let prior = if Rc::ptr_eq(&last.texture, &self.blank) {
        0
      } else {
        Rc::as_ptr(&last.texture) as usize as u64
      };
      if can_batch(prior, incoming, last.lcd, lcd) {
        if let Some(texture) = image {
          last.texture = texture;
        }
        last.count += 1;
        self.items.push(item);
        return;
      }
    }
    let texture = image.unwrap_or_else(|| Rc::clone(&self.blank));
    self.draws.push(Draw {
      start: self.items.len() as u32,
      count: 1,
      lcd,
      texture,
    });
    self.items.push(item);
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_renderer_lcd_supported(renderer: *const Renderer) -> bool {
  unsafe { renderer.as_ref() }.is_some_and(|renderer| renderer.lcd_supported)
}

#[unsafe(no_mangle)]
pub extern "C" fn mx_renderer_new(gpu: &Gpu, target: &Target) -> *mut Renderer {
  let Some(state) = gpu.state.get() else {
    return std::ptr::null_mut();
  };
  let Some(scene) = Scene::new(state, target.format()) else {
    return std::ptr::null_mut();
  };
  let Some(blank) = texture(gpu, 1, 1, 1) else {
    return std::ptr::null_mut();
  };
  let Some(layers) = Layers::new() else { return std::ptr::null_mut(); };
  let Some(atlas) = GlyphAtlas::new() else { return std::ptr::null_mut(); };
  let Some(images) = TextureCache::new(release_cached_texture) else { return std::ptr::null_mut(); };
  let Some(sprites) = TextureCache::new(release_cached_texture) else { return std::ptr::null_mut(); };
  let Some(surfaces) = SurfaceCache::new(release_cached_texture) else { return std::ptr::null_mut(); };
  let lcd_supported = scene.supports_lcd();
  #[cfg(windows)]
  let lcd_supported = lcd_supported && crate::text::supports_lcd();
  Box::into_raw(Box::new(Renderer {
    gpu,
    scene,
    lcd_supported,
    blank,
    items: Vec::new(),
    layers,
    layer_items: Vec::new(),
    edges: Vec::new(),
    path_budget: shape::path_tile_budget(),
    draws: Vec::new(),
    batches: Vec::new(),
    atlas,
    glyph_textures: Vec::new(),
    glyphs: HashMap::new(),
    images,
    sprites,
    surfaces,
  }))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mx_renderer_free(renderer: *mut Renderer) {
  if !renderer.is_null() {
    drop(unsafe { Box::from_raw(renderer) });
  }
}

#[unsafe(no_mangle)]
pub extern "C" fn mx_begin_frame(renderer: &mut Renderer) {
  renderer.items.clear();
  renderer.layers.reset();
  renderer.layer_items.clear();
  renderer.edges.clear();
  renderer.path_budget = shape::path_tile_budget();
  renderer.draws.clear();
  renderer.surfaces.begin();
  if renderer.atlas.needs_reset(renderer.glyphs.len()) {
    renderer.glyphs.clear();
    renderer.glyph_textures.clear();
    renderer.atlas.reset();
  }
  if renderer.images.len() > 16 {
    renderer.images.clear();
  }
  renderer.sprites.trim(256, 64 * 1024 * 1024);
}

#[unsafe(no_mangle)]
pub extern "C" fn mx_render(
  renderer: &mut Renderer,
  target: &mut Frame,
  width: f32,
  height: f32,
  alpha: f32,
) -> bool {
  let gpu = unsafe { &*renderer.gpu };
  renderer.upload_glyphs();
  renderer.batches.clear();
  renderer
    .batches
    .extend(renderer.draws.iter().map(|draw| Batch {
      start: draw.start,
      count: draw.count,
      lcd: u32::from(draw.lcd),
      texture: &*draw.texture.handle,
    }));
  unsafe {
    mxg_draw(
      gpu,
      target,
      &mut renderer.scene,
      width,
      height,
      alpha,
      renderer.items.as_ptr().cast(),
      renderer.items.len() as u32,
      renderer.edges.as_ptr().cast(),
      renderer.edges.len() as u32,
      renderer.batches.as_ptr(),
      renderer.batches.len() as u32,
    )
  }
}

pub fn asset_path(path: &std::path::Path) -> std::path::PathBuf {
  if path.is_absolute() {
    return path.to_owned();
  }
  if !path.is_file() {
    if let Ok(executable) = std::env::current_exe() {
      if let Some(directory) = executable.parent() {
        return directory.join(path);
      }
    }
  }
  std::env::current_dir().map_or_else(|_| path.to_owned(), |cwd| cwd.join(path))
}
