use super::super::glyph::{GlyphEntry, GlyphInfo};
use super::super::registry::GlyphMetrics;
use super::{draw::geometry, family::localized_name, font::Fonts};
use std::collections::HashMap;
use std::ffi::{CString, c_long};
use std::sync::Arc;
use windows::Win32::Graphics::DirectWrite::*;
use windows::core::Interface;

fn name(fonts: &Fonts, face: &IDWriteFontFace) -> Option<Arc<CString>> {
  let names = face
    .cast::<IDWriteFontFace3>()
    .ok()
    .and_then(|face| unsafe { face.GetFamilyNames().ok() })
    .or_else(|| {
      fonts.collections().find_map(|collection| unsafe {
        collection
          .GetFontFromFontFace(face)
          .ok()?
          .GetFontFamily()
          .ok()?
          .GetFamilyNames()
          .ok()
      })
    })?;
  let family = localized_name(&names, &fonts.locale)?;
  CString::new(family.to_string_lossy()).ok().map(Arc::new)
}

pub(super) fn design_metrics(
  face: &IDWriteFontFace,
  glyph: u16,
  size: f32,
) -> Option<GlyphMetrics> {
  let mut font = DWRITE_FONT_METRICS::default();
  unsafe { face.GetMetrics(&mut font) };
  if font.designUnitsPerEm == 0 {
    return None;
  }
  let mut glyph_metrics = DWRITE_GLYPH_METRICS::default();
  unsafe {
    face
      .GetDesignGlyphMetrics(&glyph, 1, &mut glyph_metrics, false)
      .ok()?
  };
  let scale = size / f32::from(font.designUnitsPerEm);
  let advance = glyph_metrics.advanceWidth as f32;
  let left = glyph_metrics.leftSideBearing as f32;
  let top = glyph_metrics.topSideBearing as f32;
  let width = advance - left - glyph_metrics.rightSideBearing as f32;
  let height = glyph_metrics.advanceHeight as f32 - top - glyph_metrics.bottomSideBearing as f32;
  let mut result = GlyphMetrics {
    id: u32::from(glyph),
    advance: advance * scale,
    ..Default::default()
  };
  if width > 0.0 && height > 0.0 {
    result.ink = [
      left * scale,
      (top - glyph_metrics.verticalOriginY as f32) * scale,
      width * scale,
      height * scale,
    ];
  }
  Some(result)
}

pub(super) fn inspect(fonts: &Fonts, layout: &IDWriteTextLayout, text: &str) -> Vec<GlyphEntry> {
  let mut bytes = Vec::new();
  for (offset, ch) in text.char_indices() {
    bytes.extend(std::iter::repeat_n(offset as c_long, ch.len_utf16()));
  }
  bytes.push(text.len() as c_long);
  let (glyphs, placement) = geometry(layout);
  let mut names = HashMap::new();
  glyphs
    .iter()
    .zip(placement)
    .map(|(glyph, placement)| {
      let (start, end) = placement
        .cluster
        .and_then(|(start, end)| Some((*bytes.get(start as usize)?, *bytes.get(end as usize)?)))
        .unwrap_or((-1, -1));
      let mut info = GlyphInfo {
        start,
        end,
        id: u32::from(glyph.index),
        rtl: i32::from(placement.rtl),
        x: glyph.x,
        y: glyph.y,
        advance: placement.advance,
        size: glyph.size,
        ..GlyphInfo::default()
      };
      if let Some(GlyphMetrics {
        ink: [left, top, width, height],
        ..
      }) = design_metrics(&glyph.face, glyph.index, glyph.size)
      {
        if width > 0.0 && height > 0.0 {
          info.left = glyph.x + left;
          info.top = glyph.y + top;
          info.width = width;
          info.height = height;
        }
      }
      let family = names
        .entry(glyph.face.as_raw())
        .or_insert_with(|| name(fonts, &glyph.face));
      (info, family.clone())
    })
    .collect()
}
