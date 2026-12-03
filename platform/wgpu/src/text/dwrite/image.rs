use super::shape::Shaped;
use super::{embedded, font::Fonts};
use crate::render::{GlyphBitmap, GlyphKind, Renderer};
use crate::text::Text;
use std::hash::{Hash, Hasher};
use std::mem::ManuallyDrop;
use windows::Win32::{Foundation::RECT, Graphics::DirectWrite::*};
use windows::core::Interface;

unsafe extern "C" {
  fn mx_scene_rgb_mask(coverage: *const u8, length: usize) -> bool;
}

#[derive(Eq, Hash, PartialEq)]
pub(crate) struct GlyphKey {
  face: Face,
  index: u16,
  size: u32,
  sub_x: u8,
  sub_y: u8,
  foreground: u32,
  color: bool,
  bitmap: bool,
  lcd: bool,
}

// keep the face alive for the life of the cache entry, so its pointer cannot be reused.
struct Face(IDWriteFontFace);

impl PartialEq for Face {
  fn eq(&self, other: &Self) -> bool {
    self.0.as_raw() == other.0.as_raw()
  }
}
impl Eq for Face {}

impl Hash for Face {
  fn hash<H: Hasher>(&self, state: &mut H) {
    self.0.as_raw().hash(state);
  }
}

struct Run {
  native: DWRITE_GLYPH_RUN,
  x: f32,
  y: f32,
}

impl Drop for Run {
  fn drop(&mut self) {
    unsafe { ManuallyDrop::drop(&mut self.native.fontFace) };
  }
}

fn mask(fonts: &Fonts, run: &DWRITE_GLYPH_RUN, x: f32, y: f32, lcd: bool) -> Option<(RECT, Vec<u8>)> {
  let (pixels, antialias, channels) = if lcd {
    (DWRITE_TEXTURE_CLEARTYPE_3x1, DWRITE_TEXT_ANTIALIAS_MODE_CLEARTYPE, 3)
  } else {
    (DWRITE_TEXTURE_ALIASED_1x1, DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE, 1)
  };
  let analysis = unsafe {
    fonts
      .factory
      .CreateGlyphRunAnalysis(
        run,
        None,
        DWRITE_RENDERING_MODE1_NATURAL_SYMMETRIC,
        DWRITE_MEASURING_MODE_NATURAL,
        DWRITE_GRID_FIT_MODE_DISABLED,
        antialias,
        x,
        y,
      )
      .ok()?
  };
  let rect = unsafe { analysis.GetAlphaTextureBounds(pixels).ok()? };
  let (width, height) = dimensions(rect)?;
  let mut bitmap = vec![0; (width * height * channels) as usize];
  unsafe {
    analysis
      .CreateAlphaTexture(pixels, &rect, &mut bitmap)
      .ok()?
  };
  Some((rect, bitmap))
}

pub(in crate::text) fn supports_lcd(text: &Text, sample: &Shaped) -> bool {
  let Some(fonts) = text.fonts.as_ref() else { return false; };
  sample.glyphs().iter().any(|glyph| {
    let run = Run {
      native: DWRITE_GLYPH_RUN {
        fontFace: ManuallyDrop::new(Some(glyph.face.clone())),
        fontEmSize: glyph.size,
        glyphCount: 1,
        glyphIndices: &glyph.index,
        ..DWRITE_GLYPH_RUN::default()
      },
      x: 0.25,
      y: 0.0,
    };
    mask(fonts, &run.native, run.x, run.y, true).is_some_and(|(_, coverage)| {
      // Some DirectWrite implementations fill all three channels with the same coverage.
      unsafe { mx_scene_rgb_mask(coverage.as_ptr(), coverage.len()) }
    })
  })
}

fn dimensions(rect: RECT) -> Option<(u32, u32)> {
  let w = rect.right.checked_sub(rect.left)?;
  let h = rect.bottom.checked_sub(rect.top)?;
  if (1..=1022).contains(&w) && (1..=1022).contains(&h) {
    Some((w as u32, h as u32))
  } else {
    None
  }
}

fn bitmap(rect: RECT, pixels: Vec<u8>, kind: GlyphKind) -> Option<GlyphBitmap> {
  let (width, height) = dimensions(rect)?;
  Some(GlyphBitmap {
    pixels,
    left: rect.left,
    top: -rect.top,
    width,
    height,
    kind,
  })
}

struct Layer {
  rect: RECT,
  pixels: Vec<u8>,
  color: [f32; 4],
}

fn layers(fonts: &Fonts, run: &Run, key: &GlyphKey) -> Option<GlyphBitmap> {
  let factory: &IDWriteFactory2 = &fonts.factory;
  let runs = unsafe {
    factory
      .TranslateColorGlyphRun(
        run.x,
        run.y,
        &run.native,
        None,
        DWRITE_MEASURING_MODE_NATURAL,
        None,
        0,
      )
      .ok()?
  };
  let mut layers = Vec::new();
  while unsafe { runs.MoveNext().ok()? }.as_bool() {
    let layer = unsafe { &*runs.GetCurrentRun().ok()? };
    let Some((rect, pixels)) = mask(
      fonts,
      &layer.glyphRun,
      layer.baselineOriginX,
      layer.baselineOriginY,
      false,
    ) else {
      continue;
    };
    let native = layer.runColor;
    let color = if layer.paletteIndex == u16::MAX {
      let [r, g, b, _] = key.foreground.to_be_bytes();
      [
        f32::from(r) / 255.0,
        f32::from(g) / 255.0,
        f32::from(b) / 255.0,
        1.0,
      ]
    } else {
      [native.r, native.g, native.b, native.a]
    };
    layers.push(Layer {
      rect,
      pixels,
      color,
    });
  }
  let mut bound = layers.first()?.rect;
  for layer in &layers[1..] {
    bound.left = bound.left.min(layer.rect.left);
    bound.top = bound.top.min(layer.rect.top);
    bound.right = bound.right.max(layer.rect.right);
    bound.bottom = bound.bottom.max(layer.rect.bottom);
  }
  let (width, height) = dimensions(bound)?;
  let mut pixels = vec![0; (width * height * 4) as usize];
  for layer in layers {
    let (w, _) = dimensions(layer.rect)?;
    let left = (layer.rect.left - bound.left) as usize;
    let top = (layer.rect.top - bound.top) as usize;
    for (y, row) in layer.pixels.chunks_exact(w as usize).enumerate() {
      let offset = ((top + y) * width as usize + left) * 4;
      let target = &mut pixels[offset..offset + row.len() * 4];
      for (&coverage, pixel) in row.iter().zip(target.chunks_exact_mut(4)) {
        let alpha = f32::from(coverage) * layer.color[3];
        let keep = 1.0 - alpha / 255.0;
        for (channel, &color) in pixel[..3].iter_mut().zip(&layer.color[..3]) {
          *channel = alpha.mul_add(color, f32::from(*channel) * keep).round() as u8;
        }
        pixel[3] = alpha.mul_add(1.0, f32::from(pixel[3]) * keep).round() as u8;
      }
    }
  }
  bitmap(bound, pixels, GlyphKind::Color)
}

fn raster(fonts: &Fonts, key: &GlyphKey) -> Option<GlyphBitmap> {
  let run = Run {
    native: DWRITE_GLYPH_RUN {
      fontFace: ManuallyDrop::new(Some(key.face.0.clone())),
      fontEmSize: f32::from_bits(key.size),
      glyphCount: 1,
      glyphIndices: &key.index,
      glyphAdvances: std::ptr::null(),
      glyphOffsets: std::ptr::null(),
      ..DWRITE_GLYPH_RUN::default()
    },
    x: f32::from(key.sub_x) / 4.0,
    y: f32::from(key.sub_y) / 4.0,
  };
  if key.color {
    if let Some(glyph) = layers(fonts, &run, key) {
      return Some(glyph);
    }
  }
  if key.bitmap {
    if let Some(glyph) =
      embedded::glyph(&key.face.0, key.index, run.native.fontEmSize, run.x, run.y)
    {
      return Some(glyph);
    }
  }
  if key.lcd {
    if let Some((rect, coverage)) = mask(fonts, &run.native, run.x, run.y, true) {
      let rgba = coverage.chunks_exact(3).flat_map(|rgb| [rgb[0], rgb[1], rgb[2], 0]).collect();
      return bitmap(rect, rgba, GlyphKind::Lcd);
    }
  }
  let (rect, pixels) = mask(fonts, &run.native, run.x, run.y, false)?;
  bitmap(rect, pixels, GlyphKind::Mask)
}

pub(in crate::text) fn draw(
  renderer: &mut Renderer,
  text: &mut Text,
  line: &Shaped,
  x: f32,
  y: f32,
  scale: f32,
  color: u32,
  clip: [f32; 4],
  opacity: f32,
  lcd: bool,
) {
  let Some(fonts) = text.fonts.as_ref() else {
    return;
  };
  let scale = (scale.clamp(0.25, 8.0) * 256.0).round() / 256.0;
  let pixel = |value: f32| {
    let sub = (value * scale * 4.0).round() as i32;
    (sub.div_euclid(4), sub.rem_euclid(4) as u8)
  };
  for glyph in line.glyphs() {
    let color = glyph.rgba.unwrap_or(color);
    let size = glyph.size * scale;
    if color & 255 == 0 || size > 2048.0 {
      continue;
    }
    let (x, sub_x) = pixel(x + glyph.x);
    let (y, sub_y) = pixel(y + glyph.y);
    let key = GlyphKey {
      face: Face(glyph.face.clone()),
      index: glyph.index,
      size: size.to_bits(),
      sub_x,
      sub_y,
      color: glyph.color,
      bitmap: glyph.bitmap,
      lcd: lcd && !glyph.color && !glyph.bitmap,
      foreground: if glyph.color { color & 0xffffff00 } else { 0 },
    };
    let cached = if let Some(cached) = renderer.glyphs.get(&key) {
      *cached
    } else {
      let cached = raster(fonts, &key).and_then(|bitmap| renderer.cache_glyph_bitmap(bitmap));
      renderer.glyphs.insert(key, cached);
      cached
    };
    if let Some(glyph) = cached {
      renderer.paint_glyph(glyph, [x, y], scale, clip, color, opacity);
    }
  }
}
