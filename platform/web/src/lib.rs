#[path = "../../svg/src/animation.rs"]
mod animation;
mod assets;
#[path = "../../svg/src/bidi.rs"]
mod bidi;
#[path = "../../svg/src/clipboard.rs"]
mod clipboard;
#[path = "../../wgpu/src/render/glyph_atlas.rs"]
mod glyph_atlas;
#[path = "../../wgpu/src/render/instance.rs"]
mod instance;
#[path = "../../wgpu/src/layers.rs"]
mod layers;
#[path = "../../wgpu/src/render/shape.rs"]
mod shape;
#[path = "../../svg/src/svgraster.rs"]
mod svgraster;
#[path = "../../wgpu/src/text/mod.rs"]
mod text;
mod texture;
#[path = "../../wgpu/src/render/texturecache.rs"]
mod texturecache;
#[path = "../../wgpu/src/render/surfacecache.rs"]
mod surfacecache;
#[path = "../../svg/src/word.rs"]
mod word;

mod render {
  pub(crate) use super::{Canvas, Renderer};
}

use cosmic_text::SwashImage;
use glyph_atlas::{GlyphAtlas, GlyphBitmap, Placement as Glyph, SIDE};
use instance::{Instance, color};
use layers::{Layers, can_batch};
use std::collections::HashMap;
use std::sync::atomic::{AtomicU32, Ordering};
use text::GlyphKey;
use texture::Textures;

#[repr(C)]
struct Batch {
  start: u32,
  count: u32,
  texture: u32,
  lcd: u32,
}

static NEXT_TEXTURE: AtomicU32 = AtomicU32::new(1);

fn texture_id() -> u32 {
  NEXT_TEXTURE.fetch_add(1, Ordering::Relaxed)
}

pub(crate) struct Renderer {
  items: Vec<Instance>,
  layers: Layers,
  layer_items: Vec<(Instance, u32)>,
  edges: Vec<[f32; 4]>,
  path_budget: usize,
  batches: Vec<Batch>,
  atlas: GlyphAtlas,
  glyph_textures: Vec<u32>,
  descriptors: Vec<TextureData>,
  textures: Textures,
  pub(crate) glyphs: HashMap<GlyphKey, Option<Glyph>>,
}

impl Renderer {
  fn append(&mut self, item: Instance, texture: Option<u32>) {
    let texture = texture.unwrap_or(0);
    if self.layers.active() {
      self.layers.record(item.rect, item.clip, item.params, texture.into());
      self.layer_items.push((item, texture));
      return;
    }
    self.append_ordered(item, texture);
  }

  pub(crate) fn begin_layer(&mut self) { self.layers.begin(); }

  pub(crate) fn end_layer(&mut self) {
    if !self.layers.end() {
      return;
    }
    for i in 0..self.layers.order().len() {
      let (item, texture) = self.layer_items[self.layers.order()[i]];
      self.append_ordered(item, texture);
    }
    self.layer_items.clear();
  }

  fn append_ordered(&mut self, item: Instance, texture: u32) {
    let lcd = u32::from(item.is_lcd());
    if let Some(batch) = self.batches.last_mut() {
      if can_batch(batch.texture.into(), texture.into(), batch.lcd != 0, lcd != 0) {
        if texture != 0 {
          batch.texture = texture;
        }
        batch.count += 1;
        self.items.push(item);
        return;
      }
    }
    self.batches.push(Batch {
      start: self.items.len() as u32,
      count: 1,
      texture,
      lcd,
    });
    self.items.push(item);
  }

  pub(crate) fn cache_glyph(&mut self, bitmap: SwashImage) -> Option<Glyph> {
    let placement = self.atlas.insert(&GlyphBitmap::from_swash(bitmap))?;
    let page = placement.page as usize;
    if self.glyph_textures.len() <= page {
      self.glyph_textures.resize_with(page + 1, texture_id);
    }
    Some(placement)
  }

  pub(crate) fn paint_glyph(
    &mut self,
    glyph: Glyph,
    position: [i32; 2],
    scale: f32,
    clip: [f32; 4],
    rgba: u32,
    opacity: f32,
  ) {
    let item = glyph.instance(position, scale, clip, rgba, opacity);
    if let (Some(item), Some(&texture)) = (item, self.glyph_textures.get(glyph.page as usize)) {
      self.append(item, Some(texture));
    }
  }
}

#[repr(C)]
pub struct Canvas {
  renderer: *mut Renderer,
  scale: f32,
  lcd_supported: bool,
  lcd: bool,
}

impl Canvas {
  pub(crate) fn select_lcd(&mut self, requested: bool) {
    self.lcd = requested && self.lcd_supported;
  }
}

#[unsafe(no_mangle)]
pub extern "C" fn mxw_scene_new() -> *mut Canvas {
  let Some(layers) = Layers::new() else { return std::ptr::null_mut(); };
  let Some(atlas) = GlyphAtlas::new() else { return std::ptr::null_mut(); };
  let Some(textures) = Textures::new() else { return std::ptr::null_mut(); };
  let renderer = Box::into_raw(Box::new(Renderer {
    items: Vec::new(),
    layers,
    layer_items: Vec::new(),
    edges: Vec::new(),
    path_budget: shape::path_tile_budget(),
    batches: Vec::new(),
    atlas,
    glyph_textures: Vec::new(),
    descriptors: Vec::new(),
    textures,
    glyphs: HashMap::new(),
  }));
  Box::into_raw(Box::new(Canvas {
    renderer,
    scale: 1.0,
    lcd_supported: false,
    lcd: false,
  }))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxw_scene_free(canvas: *mut Canvas) {
  if !canvas.is_null() {
    let canvas = unsafe { Box::from_raw(canvas) };
    drop(unsafe { Box::from_raw(canvas.renderer) });
  }
}

#[unsafe(no_mangle)]
pub extern "C" fn mxw_scene_begin(canvas: &mut Canvas, scale: f32, lcd_supported: i32) {
  canvas.scale = scale;
  canvas.lcd_supported = lcd_supported != 0;
  canvas.lcd = false;
  let renderer = unsafe { &mut *canvas.renderer };
  renderer.items.clear();
  renderer.layers.reset();
  renderer.layer_items.clear();
  renderer.edges.clear();
  renderer.batches.clear();
  renderer.textures.begin();
  renderer.path_budget = shape::path_tile_budget();
  if renderer.atlas.needs_reset(renderer.glyphs.len()) {
    renderer.glyphs.clear();
    renderer.glyph_textures.clear();
    renderer.atlas.reset();
  }
}

#[repr(C)]
struct TextureData {
  pixels: *const u8,
  id: u32,
  width: u32,
  height: u32,
  channels: u32,
  revision: u32,
}

#[repr(C)]
pub struct SceneData {
  items: *const Instance,
  items_size: usize,
  edges: *const [f32; 4],
  edges_size: usize,
  batches: *const Batch,
  batch_count: usize,
  textures: *const TextureData,
  texture_count: usize,
}

#[unsafe(no_mangle)]
pub extern "C" fn mxw_scene_data(canvas: &mut Canvas, data: &mut SceneData) {
  let renderer = unsafe { &mut *canvas.renderer };
  renderer.descriptors.clear();
  renderer
    .descriptors
    .extend(renderer.glyph_textures.iter().enumerate().filter_map(|(index, &id)| {
      let page = renderer.atlas.page(index as u32)?;
      Some(TextureData {
        pixels: page.pixels,
        id,
        width: SIDE,
        height: SIDE,
        channels: page.channels,
        revision: page.revision,
      })
    }));
  renderer.textures.describe(&mut renderer.descriptors);
  *data = SceneData {
    items: renderer.items.as_ptr(),
    items_size: renderer.items.len() * size_of::<Instance>(),
    edges: renderer.edges.as_ptr(),
    edges_size: renderer.edges.len() * size_of::<[f32; 4]>(),
    batches: renderer.batches.as_ptr(),
    batch_count: renderer.batches.len(),
    textures: renderer.descriptors.as_ptr(),
    texture_count: renderer.descriptors.len(),
  };
}
