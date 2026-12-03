use super::surfacecache::{SurfaceAccess, SurfaceCache};
use super::texturecache::{TextureCache, TextureKey};
use super::{TextureData, texture_id};
use std::{ffi::c_void, ptr, sync::Arc};

const MAX_SPRITE_BYTES: u64 = 64 * 1024 * 1024;

pub(super) struct Pixels {
  pub width: u32,
  pub height: u32,
  pub rgba: Arc<[u8]>,
}

struct Texture {
  id: u32,
  pixels: Pixels,
}

impl Texture {
  fn new(pixels: Pixels) -> Self {
    Self { id: texture_id(), pixels }
  }

  fn description(&self, revision: u32) -> TextureData {
    TextureData {
      pixels: self.pixels.rgba.as_ptr(),
      id: self.id,
      width: self.pixels.width,
      height: self.pixels.height,
      channels: 4,
      revision,
    }
  }
}

pub(super) struct Textures {
  sprites: TextureCache<Texture>,
  surfaces: SurfaceCache<Texture>,
}

unsafe extern "C" fn release_texture(texture: *const c_void) {
  drop(unsafe { Box::from_raw(texture.cast::<Texture>().cast_mut()) });
}

impl Textures {
  pub fn new() -> Option<Self> {
    Some(Self {
      sprites: TextureCache::new(release_texture)?,
      surfaces: SurfaceCache::new(release_texture)?,
    })
  }

  pub fn begin(&mut self) {
    self.surfaces.begin();
    self.sprites.trim(256, MAX_SPRITE_BYTES);
  }

  pub fn describe(&self, descriptions: &mut Vec<TextureData>) {
    self.sprites.visit(|texture| descriptions.push(texture.description(1)));
    self.surfaces.visit(|texture, upload| descriptions.push(texture.description(upload)));
  }

  pub fn sprite(&mut self, key: &TextureKey<'_>, pixels: impl FnOnce() -> Option<Pixels>) -> Option<u32> {
    if let Some(texture) = self.sprites.get(key) {
      return Some(texture.id);
    }
    let pixels = pixels()?;
    let cost = pixels.rgba.len() as u64;
    let texture = Texture::new(pixels);
    let id = texture.id;
    let texture = Box::into_raw(Box::new(texture));
    if !unsafe { self.sprites.insert(key, texture, cost) } {
      unsafe { release_texture(texture.cast()) };
      return None;
    }
    Some(id)
  }

  pub fn surface(
    &mut self,
    id: u64,
    version: u64,
    width: u32,
    height: u32,
    pixels: impl FnOnce() -> Arc<[u8]>,
  ) -> Option<u32> {
    let (texture_id, reference) = match self.surfaces.select(id, version, width, height) {
      SurfaceAccess::Cached(texture) => return Some(unsafe { (*texture).id }),
      SurfaceAccess::Update(texture) => {
        let texture = unsafe { &mut *texture.cast_mut() };
        texture.pixels = Pixels { width, height, rgba: pixels() };
        (texture.id, ptr::null())
      }
      SurfaceAccess::Create => {
        let texture = Texture::new(Pixels { width, height, rgba: pixels() });
        (texture.id, Box::into_raw(Box::new(texture)).cast_const())
      }
    };
    if !unsafe { self.surfaces.store(id, version, width, height, reference) } {
      if !reference.is_null() { unsafe { release_texture(reference.cast()) }; }
      return None;
    }
    Some(texture_id)
  }
}
