#[cfg(windows)]
use super::image::draw;
#[cfg(not(windows))]
use super::{GlyphKey, Text, lcd, shape::Shaped};
use super::{regular, rich::Rich, string, with_text};
use crate::render::Canvas;
#[cfg(not(windows))]
use crate::render::Renderer;
use std::ffi::c_char;

#[cfg(not(windows))]
fn draw(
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
  let mut top = y;
  let scale = (scale.clamp(0.25, 8.0) * 256.0).round() / 256.0;
  for row in &line.rows {
    let baseline = ((top + row.max_ascent) * scale).round();
    for glyph in &row.glyphs {
      let color = glyph
        .color_opt
        .map_or(color, |color| color.0.rotate_left(8));
      if color & 255 == 0 || glyph.font_size * scale > 2048.0 {
        continue;
      }
      let physical = glyph.physical((x * scale, baseline), scale);
      let shape = physical.cache_key;
      let lcd = lcd && !shape.flags.contains(cosmic_text::CacheKeyFlags::PIXEL_FONT);
      let key = GlyphKey { shape, lcd };
      if !renderer.glyphs.contains_key(&key) {
        let bitmap = if lcd { lcd::raster(text, shape) } else { None }
          .or_else(|| text.swash.get_image_uncached(&mut text.fonts, shape));
        let glyph = bitmap.and_then(|bitmap| renderer.cache_glyph(bitmap));
        renderer.glyphs.insert(key, glyph);
      }
      if let Some(glyph) = renderer.glyphs.get(&key).copied().flatten() {
        renderer.paint_glyph(glyph, [physical.x, physical.y], scale, clip, color, opacity);
      }
    }
    top += row.max_ascent + row.max_descent;
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_text_rendering(frame: *mut Canvas, mode: i32) {
  if let Some(frame) = unsafe { frame.as_mut() } {
    frame.select_lcd(mode == 2);
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_text(
  frame: *mut Canvas,
  text: *const c_char,
  x: f32,
  y: f32,
  size: f32,
  font: i32,
  color: u32,
  cx: f32,
  cy: f32,
  cw: f32,
  ch: f32,
  opacity: f32,
) {
  let Some(frame) = (unsafe { frame.as_mut() }) else {
    return;
  };
  if cw <= 0.0 || ch <= 0.0 || opacity <= 0.0 || color & 255 == 0 {
    return;
  }
  if let Some(line) = regular(unsafe { string(text) }, size, font) {
    let renderer = unsafe { &mut *frame.renderer };
    with_text(|system| {
      draw(
        renderer,
        system,
        &line,
        x,
        y,
        frame.scale,
        color,
        [cx, cy, cw, ch],
        opacity,
        frame.lcd,
      )
    });
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_rich_paint(
  line: *mut Rich,
  frame: *mut Canvas,
  x: f32,
  y: f32,
  cx: f32,
  cy: f32,
  cw: f32,
  ch: f32,
  opacity: f32,
) {
  let Some(frame) = (unsafe { frame.as_mut() }) else {
    return;
  };
  if cw <= 0.0 || ch <= 0.0 || opacity <= 0.0 {
    return;
  }
  let Some(shape) = (unsafe { line.as_mut() }).and_then(Rich::shape) else {
    return;
  };
  let renderer = unsafe { &mut *frame.renderer };
  with_text(|system| {
    draw(
      renderer,
      system,
      shape,
      x,
      y,
      frame.scale,
      0xffffffff,
      [cx, cy, cw, ch],
      opacity,
      frame.lcd,
    )
  });
}
