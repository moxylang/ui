use super::glyph_atlas::{GlyphBitmap, SIDE};
use super::{Glyph, Renderer, Texture, texture};
use crate::scene::mxg_texture_write;
#[cfg(not(windows))]
use cosmic_text::SwashImage;
use std::rc::Rc;

pub(super) struct GlyphTexture {
  image: Rc<Texture>,
  revision: u32,
}

impl Renderer {
  pub(super) fn upload_glyphs(&mut self) {
    let gpu = unsafe { &*self.gpu };
    for (index, texture) in self.glyph_textures.iter_mut().enumerate() {
      let (Some(texture), Some(page)) = (texture, self.atlas.page(index as u32)) else { continue; };
      if texture.revision != page.revision {
        unsafe { mxg_texture_write(gpu, &texture.image.handle, page.pixels) };
        texture.revision = page.revision;
      }
    }
  }

  #[cfg(not(windows))]
  pub(crate) fn cache_glyph(&mut self, bitmap: SwashImage) -> Option<Glyph> {
    self.cache_glyph_bitmap(GlyphBitmap::from_swash(bitmap))
  }

  pub(crate) fn cache_glyph_bitmap(&mut self, bitmap: GlyphBitmap) -> Option<Glyph> {
    let glyph = self.atlas.insert(&bitmap)?;
    let index = glyph.page as usize;
    if self.glyph_textures.len() <= index {
      self.glyph_textures.resize_with(index + 1, || None);
    }
    let entry = &mut self.glyph_textures[index];
    if entry.is_none() {
      let page = self.atlas.page(glyph.page)?;
      let image = texture(unsafe { &*self.gpu }, SIDE, SIDE, page.channels)?;
      *entry = Some(GlyphTexture { image, revision: 0 });
    }
    Some(glyph)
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
    let Some(item) = glyph.instance(position, scale, clip, rgba, opacity) else { return; };
    if let Some(texture) = self.glyph_textures.get(glyph.page as usize).and_then(Option::as_ref) {
      self.append(item, Some(Rc::clone(&texture.image)));
    }
  }
}
