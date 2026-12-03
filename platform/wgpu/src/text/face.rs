use super::Style;
use cosmic_text::{
  Attrs, AttrsList, CacheKeyFlags, Color, Family, FeatureTag, Font, FontFeatures, FontSystem,
  Metrics, Stretch, Weight,
  fontdb::{Database, FaceInfo, ID, Query, Style as Slant},
};
use std::collections::BTreeSet;
use std::sync::Arc;
use unicode_segmentation::UnicodeSegmentation;

fn family(name: &str) -> Family<'_> {
  if name.eq_ignore_ascii_case("sans") || name.eq_ignore_ascii_case("sans-serif") {
    Family::SansSerif
  } else if name.eq_ignore_ascii_case("serif") {
    Family::Serif
  } else if name.eq_ignore_ascii_case("monospace") {
    Family::Monospace
  } else {
    Family::Name(name)
  }
}

impl Style {
  fn preset(&self) -> Family<'static> {
    match self.font {
      2 => Family::Monospace,
      3 => Family::Serif,
      _ => Family::SansSerif,
    }
  }

  fn linux_slant(&self) -> Slant {
    match self.slant() {
      1 => Slant::Italic,
      2 => Slant::Oblique,
      _ => Slant::Normal,
    }
  }

  fn query(&self, db: &Database, family: Family<'_>) -> Option<ID> {
    db.query(&Query {
      families: &[family],
      weight: Weight(self.weight()),
      stretch: Stretch::Normal,
      style: self.linux_slant(),
    })
  }

  pub(super) fn candidates(&self, db: &Database) -> Vec<ID> {
    let preferred = if self.family.is_empty() {
      self.preset()
    } else {
      family(&self.family)
    };
    std::iter::once(preferred)
      .chain(
        self
          .fallbacks
          .split(',')
          .map(str::trim)
          .filter(|name| !name.is_empty())
          .map(family),
      )
      .chain(std::iter::once(self.preset()))
      .filter_map(|family| {
        let name = db.family_name(&family);
        self.query(db, family).or_else(|| {
          // installed face names are preserved in fontdb, which matches case-sensitively
          let (exact, _) = db
            .faces()
            .flat_map(|face| &face.families)
            .find(|(actual, _)| actual.eq_ignore_ascii_case(name))?;
          self.query(db, Family::Name(exact))
        })
      })
      .collect()
  }

  pub(super) fn match_face(&self, fonts: &mut FontSystem, id: ID) -> Option<(FaceInfo, Arc<Font>)> {
    let mut info = fonts.db().face(id)?.clone();
    let weight = Weight(self.weight());
    let font = fonts.get_font(id, info.weight)?;
    if info.weight != weight {
      let axis = font
        .as_swash()
        .variations()
        .find_by_tag(swash::Tag::from_be_bytes(*b"wght"));
      if let Some(axis) = axis {
        let target = Weight(f32::from(weight.0).clamp(axis.min_value(), axis.max_value()) as u16);
        if info.weight != target {
          // cosmic-text 0.16 requires an exact family/weight match in its fallback iterator.
          let family = Family::Name(&info.families.first()?.0);
          let existing = fonts
            .db()
            .query(&Query {
              families: &[family],
              weight: target,
              stretch: info.stretch,
              style: info.style,
            })
            .and_then(|id| fonts.db().face(id))
            .filter(|face| face.weight == target);
          if let Some(existing) = existing {
            info = existing.clone();
          } else {
            info.weight = target;
            info.id = fonts.db_mut().push_face_info(info.clone());
          }
        }
      }
    }
    let font = if info.id == id {
      font
    } else {
      fonts.get_font(info.id, info.weight)?
    };
    Some((info, font))
  }

  fn attrs<'a>(&self, info: &'a FaceInfo) -> Attrs<'a> {
    let family = info
      .families
      .first()
      .map_or(self.preset(), |(name, _)| Family::Name(name));
    let mut features = FontFeatures::new();
    for (tag, value) in &self.features {
      features.set(FeatureTag::new(tag), *value);
    }
    let mut attrs = Attrs::new()
      .family(family)
      .weight(info.weight)
      .style(info.style)
      .stretch(info.stretch)
      .metrics(Metrics::new(self.size, self.size))
      .font_features(features);
    if info.style == Slant::Normal && self.linux_slant() != Slant::Normal {
      attrs = attrs.cache_key_flags(CacheKeyFlags::FAKE_ITALIC);
    }
    if let Some(color) = self.color {
      attrs = attrs.color(Color(color.rotate_right(8)));
    }
    attrs
  }

  pub(super) fn add(&self, fonts: &mut FontSystem, text: &str, at: usize, attrs: &mut AttrsList) {
    let end = at + text.len();
    let mut faces = Vec::new();
    let mut seen = BTreeSet::new();
    for id in self.candidates(fonts.db()) {
      if seen.insert(id) {
        if let Some(face) = self.match_face(fonts, id) {
          faces.push(face);
        }
      }
    }
    let Some((first, _)) = faces.first() else {
      return;
    };
    if faces.len() == 1 {
      attrs.add_span(at..end, &self.attrs(first));
      return;
    }

    let mut from = at;
    let mut active = first;
    for (index, cluster) in text.grapheme_indices(true) {
      let selected = faces
        .iter()
        .find(|(_, face)| {
          let map = face.as_swash().charmap();
          cluster.chars().all(|ch| {
            ch.is_control()
              || matches!(ch, '\u{200c}' | '\u{200d}' | '\u{fe0e}' | '\u{fe0f}')
              || map.map(ch) != 0
          })
        })
        .map_or(first, |(info, _)| info);
      if selected.id != active.id {
        attrs.add_span(from..at + index, &self.attrs(active));
        active = selected;
        from = at + index;
      }
    }
    attrs.add_span(from..end, &self.attrs(active));
  }
}
