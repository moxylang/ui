use super::{rich::Rich, shape::Shaped, with_text};
use std::ffi::{CString, c_char, c_long, c_void};
use std::sync::Arc;

#[repr(C)]
#[derive(Default)]
pub(in crate::text) struct GlyphInfo {
  pub start: c_long,
  pub end: c_long,
  pub id: u32,
  pub rtl: i32,
  pub x: f32,
  pub y: f32,
  pub advance: f32,
  pub size: f32,
  pub left: f32,
  pub top: f32,
  pub width: f32,
  pub height: f32,
}

pub(in crate::text) type GlyphEntry = (GlyphInfo, Option<Arc<CString>>);

#[cfg(not(windows))]
pub(super) fn outline_bounds(
  context: &mut swash::scale::ScaleContext,
  face: swash::FontRef<'_>,
  coords: &[swash::NormalizedCoord],
  glyph: u16,
  size: f32,
  fake_italic: bool,
) -> [f32; 4] {
  use swash::zeno::{Angle, Transform};

  let mut scale = context
    .builder(face)
    .size(size)
    .normalized_coords(coords)
    .build();
  let Some(mut outline) = scale
    .scale_color_outline(glyph)
    .or_else(|| scale.scale_outline(glyph))
  else {
    return [0.0; 4];
  };
  if fake_italic {
    outline.transform(&Transform::skew(
      Angle::from_degrees(14.0),
      Angle::from_degrees(0.0),
    ));
  }
  let bounds = outline.bounds();
  let (width, height) = (bounds.max.x - bounds.min.x, bounds.max.y - bounds.min.y);
  if width > 0.0 && height > 0.0 {
    [bounds.min.x, -bounds.max.y, width, height]
  } else {
    [0.0; 4]
  }
}

#[cfg(not(windows))]
fn inspect(line: &Shaped) -> Vec<GlyphEntry> {
  use cosmic_text::CacheKeyFlags;
  use std::collections::HashMap;
  use swash::scale::ScaleContext;

  with_text(|system| {
    let fonts = &mut system.fonts;
    let mut scaler = ScaleContext::new();
    let mut names = HashMap::new();
    let mut result = Vec::new();
    let mut top = 0.0;
    for row in &line.rows {
      let baseline = top + row.max_ascent;
      for glyph in &row.glyphs {
        let family = names.entry(glyph.font_id).or_insert_with(|| {
          let name = &fonts.db().face(glyph.font_id)?.families.first()?.0;
          CString::new(name.as_str()).ok().map(Arc::new)
        });
        let mut info = GlyphInfo {
          start: glyph.start as c_long,
          end: glyph.end as c_long,
          id: u32::from(glyph.glyph_id),
          rtl: i32::from(glyph.level.is_rtl()),
          x: glyph.font_size.mul_add(glyph.x_offset, glyph.x),
          y: baseline + glyph.y - glyph.font_size * glyph.y_offset,
          advance: glyph.w,
          size: glyph.font_size,
          ..GlyphInfo::default()
        };
        if let Some(font) = fonts.get_font(glyph.font_id, glyph.font_weight) {
          let face = font.as_swash();
          let weight = swash::Tag::from_be_bytes(*b"wght");
          let coords: Vec<_> = face
            .variations()
            .normalized_coords([(weight, f32::from(glyph.font_weight.0))])
            .collect();
          let [left, top, width, height] = outline_bounds(
            &mut scaler,
            face,
            &coords,
            glyph.glyph_id,
            glyph.font_size,
            glyph.cache_key_flags.contains(CacheKeyFlags::FAKE_ITALIC),
          );
          if width > 0.0 && height > 0.0 {
            info.left = info.x + left;
            info.top = info.y + top;
            info.width = width;
            info.height = height;
          }
        }
        result.push((info, family.clone()));
      }
      top += row.max_ascent + row.max_descent;
    }
    result
  })
}

#[cfg(windows)]
fn inspect(line: &Shaped) -> Vec<GlyphEntry> {
  with_text(|system| {
    system
      .fonts
      .as_ref()
      .map_or_else(Vec::new, |fonts| line.inspect(fonts))
  })
}

type Emit = extern "C" fn(*mut c_void, *const c_void, *const c_char);

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_rich_glyphs(
  line: *mut Rich,
  emit: Option<Emit>,
  context: *mut c_void,
) {
  if let (Some(line), Some(emit)) = (unsafe { line.as_mut() }.and_then(Rich::shape), emit) {
    // run the caller outside the font system lock
    for (glyph, name) in inspect(line) {
      let family = name
        .as_deref()
        .map_or(std::ptr::null(), |name| name.as_ptr());
      emit(context, std::ptr::from_ref(&glyph).cast(), family);
    }
  }
}
