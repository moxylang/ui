use super::Text;
use cosmic_text::{CacheKey, CacheKeyFlags, SwashImage};
use swash::scale::{Render, Source, StrikeWith};
use swash::zeno::{Angle, Format, Transform, Vector};

pub(super) fn raster(text: &mut Text, key: CacheKey) -> Option<SwashImage> {
  let font = text.fonts.get_font(key.font_id, key.font_weight)?;
  let face = font.as_swash();
  let wght = swash::Tag::from_be_bytes(*b"wght");
  let weight = face.variations().find_by_tag(wght).map(|axis| swash::Setting {
    tag: wght,
    value: f32::from(key.font_weight.0).clamp(axis.min_value(), axis.max_value()),
  });
  let mut scaler = text.lcd_scaler.builder(face)
    .size(f32::from_bits(key.font_size_bits))
    .hint(!key.flags.contains(CacheKeyFlags::DISABLE_HINTING))
    .variations(weight)
    .build();
  let skew = key.flags.contains(CacheKeyFlags::FAKE_ITALIC)
    .then(|| Transform::skew(Angle::from_degrees(14.0), Angle::from_degrees(0.0)));
  Render::new(&[
    Source::ColorOutline(0),
    Source::ColorBitmap(StrikeWith::BestFit),
    Source::Outline,
  ])
    // shifting the outline right samples the leftmost (red) stripe
    .format(Format::CustomSubpixel([1.0 / 3.0, 0.0, -1.0 / 3.0]))
    .offset(Vector::new(key.x_bin.as_float(), key.y_bin.as_float()))
    .transform(skew)
    .render(&mut scaler, key.glyph_id)
}
