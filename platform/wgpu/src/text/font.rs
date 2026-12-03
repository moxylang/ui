use super::{
  Style,
  glyph::outline_bounds,
  registry::{FontMetrics, GlyphMetrics},
};
use cosmic_text::{
  Family, Font, FontSystem, Weight,
  fontdb::{Database, ID, Source, Style as Slant},
};
use std::collections::BTreeSet;
use std::ffi::CString;
use std::sync::Arc;

fn available(db: &Database, family: Family<'_>, names: &[&str], monospace: bool) -> Option<String> {
  let configured = db.family_name(&family);
  std::iter::once(configured)
    .chain(names.iter().copied())
    .find_map(|name| {
      db.faces()
        .flat_map(|face| &face.families)
        .find(|(family, _)| family.eq_ignore_ascii_case(name))
        .map(|(family, _)| family.clone())
    })
    .or_else(|| {
      db.faces()
        .find(|face| face.monospaced == monospace)
        .or_else(|| db.faces().next())
        .and_then(|face| face.families.first().map(|(name, _)| name.clone()))
    })
}

fn configure_families(db: &mut Database) {
  if let Some(name) = available(
    db,
    Family::SansSerif,
    &["Noto Sans", "DejaVu Sans", "Liberation Sans", "Open Sans"],
    false,
  ) {
    db.set_sans_serif_family(name);
  }
  if let Some(name) = available(
    db,
    Family::Serif,
    &["Noto Serif", "DejaVu Serif", "Liberation Serif"],
    false,
  ) {
    db.set_serif_family(name);
  }
  if let Some(name) = available(
    db,
    Family::Monospace,
    &[
      "Noto Sans Mono",
      "Noto Mono",
      "DejaVu Sans Mono",
      "Liberation Mono",
    ],
    true,
  ) {
    db.set_monospace_family(name);
  }
}

pub(super) type System = FontSystem;

pub(super) fn system() -> System {
  #[cfg(target_family = "wasm")]
  return FontSystem::new_with_locale_and_db("en-US".into(), Database::new());

  #[cfg(not(target_family = "wasm"))]
  {
    let mut db = Database::new();
    db.load_system_fonts();
    configure_families(&mut db);
    let locale = sys_locale::get_locale().unwrap_or_else(|| "en-US".into());
    FontSystem::new_with_locale_and_db(locale, db)
  }
}

pub(super) fn register(fonts: &mut System, bytes: &Arc<Vec<u8>>) -> bool {
  let db = fonts.db_mut();
  let first = db.is_empty();
  if db
    .load_font_source(Source::Binary(bytes.clone()))
    .is_empty()
  {
    return false;
  }
  if first {
    configure_families(db);
  }
  true
}

pub(super) fn families(fonts: &System) -> BTreeSet<CString> {
  fonts
    .db()
    .faces()
    .filter_map(|face| face.families.first())
    .filter_map(|(name, _)| CString::new(name.as_str()).ok())
    .collect()
}

fn glyph_height(face: &Font, size: f32, weight: Weight, ch: char) -> f32 {
  let font = face.as_swash();
  let glyph = font.charmap().map(ch);
  if glyph == 0 {
    return 0.0;
  }
  let mut context = swash::scale::ScaleContext::new();
  let mut scaler = context
    .builder(font)
    .size(size)
    .variations(&[(swash::Tag::from_be_bytes(*b"wght"), f32::from(weight.0))])
    .build();
  scaler
    .scale_outline(glyph)
    .map_or(0.0, |outline| outline.bounds().max.y.max(0.0))
}

pub(super) fn metrics(fonts: &mut System, style: &Style) -> Option<FontMetrics> {
  let id = style.candidates(fonts.db()).into_iter().next()?;
  let (info, face) = style.match_face(fonts, id)?;
  Some(face_metrics(&face, info.weight, style.size))
}

fn face_metrics(face: &Font, weight: Weight, size: f32) -> FontMetrics {
  let metrics = face.metrics();
  let scale = size / f32::from(metrics.units_per_em);
  FontMetrics {
    ascent: metrics.ascent * scale,
    descent: metrics.descent.abs() * scale,
    leading: metrics.leading.max(0.0) * scale,
    cap_height: metrics.cap_height.map_or_else(
      || glyph_height(face, size, weight, 'H'),
      |height| height * scale,
    ),
    x_height: metrics.x_height.map_or_else(
      || glyph_height(face, size, weight, 'x'),
      |height| height * scale,
    ),
    units_per_em: i32::from(metrics.units_per_em),
  }
}

pub(super) struct ResolvedFace {
  id: ID,
  weight: Weight,
  fake_italic: bool,
  face: Arc<Font>,
  pub family: CString,
}

impl PartialEq for ResolvedFace {
  fn eq(&self, other: &Self) -> bool {
    (self.id, self.weight, self.fake_italic) == (other.id, other.weight, other.fake_italic)
  }
}

pub(super) fn resolve(fonts: &mut System, style: &Style) -> Option<ResolvedFace> {
  let id = style.candidates(fonts.db()).into_iter().next()?;
  let (info, face) = style.match_face(fonts, id)?;
  Some(ResolvedFace {
    id: info.id,
    weight: info.weight,
    fake_italic: info.style == Slant::Normal && style.slant() != 0,
    face,
    family: CString::new(info.families.first()?.0.as_str()).ok()?,
  })
}

impl ResolvedFace {
  pub fn metrics(&self, size: f32) -> Option<FontMetrics> {
    Some(face_metrics(&self.face, self.weight, size))
  }

  pub fn glyph(&self, scalar: char, size: f32) -> Option<GlyphMetrics> {
    let face = self.face.as_swash();
    let glyph = face.charmap().map(scalar);
    if glyph == 0 {
      return None;
    }
    let weight = swash::Tag::from_be_bytes(*b"wght");
    let coords: Vec<_> = face
      .variations()
      .normalized_coords([(weight, f32::from(self.weight.0))])
      .collect();
    let mut scaler = swash::scale::ScaleContext::new();
    Some(GlyphMetrics {
      id: u32::from(glyph),
      advance: face.glyph_metrics(&coords).scale(size).advance_width(glyph),
      ink: outline_bounds(&mut scaler, face, &coords, glyph, size, self.fake_italic),
    })
  }
}
