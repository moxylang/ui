use super::super::Style;
use super::{embedded, font::Fonts};
use unicode_segmentation::UnicodeSegmentation;
use windows::Win32::Graphics::DirectWrite::*;
use windows::core::{BOOL, HSTRING, Interface, Result, w};

fn family_index(collection: &IDWriteFontCollection, name: &HSTRING) -> Option<u32> {
  let mut index = 0;
  let mut found = BOOL(0);
  unsafe { collection.FindFamilyName(name, &mut index, &mut found) }.ok()?;
  found.as_bool().then_some(index)
}

pub(super) fn family_name(
  collection: &IDWriteFontCollection,
  index: u32,
  locale: &HSTRING,
) -> Option<HSTRING> {
  let names = unsafe {
    collection
      .GetFontFamily(index)
      .ok()?
      .GetFamilyNames()
      .ok()?
  };
  localized_name(&names, locale)
}

pub(super) fn localized_name(names: &IDWriteLocalizedStrings, locale: &HSTRING) -> Option<HSTRING> {
  let mut index = 0;
  let mut found = BOOL(0);
  unsafe { names.FindLocaleName(locale, &mut index, &mut found) }.ok()?;
  if !found.as_bool() {
    unsafe { names.FindLocaleName(w!("en-US"), &mut index, &mut found) }.ok()?;
  }
  if !found.as_bool() {
    index = 0;
  }
  let length = unsafe { names.GetStringLength(index).ok()? } as usize;
  let mut buffer = vec![0; length + 1];
  unsafe { names.GetString(index, &mut buffer) }.ok()?;
  Some(HSTRING::from_wide(&buffer[..length]))
}

impl Fonts {
  fn default_family(&self, preset: i32) -> Option<Family> {
    let names: &[&str] = match preset {
      2 => &[
        "Cascadia Mono",
        "Consolas",
        "Noto Sans Mono",
        "Noto Mono",
        "Courier New",
      ],
      3 => &["Georgia", "Cambria", "Noto Serif", "Times New Roman"],
      _ => &[
        "Segoe UI",
        "Noto Sans",
        "Arial",
        "Tahoma",
        "Liberation Sans",
      ],
    };
    let name = names
      .iter()
      .map(|name| HSTRING::from(*name))
      .find(|name| family_index(&self.system, name).is_some())
      .or_else(|| family_name(&self.system, 0, &self.locale))?;
    Some(Family {
      name,
      collection: self.system.clone(),
    })
  }

  fn family(&self, name: &str) -> Option<Family> {
    match name.to_ascii_lowercase().as_str() {
      "sans" | "sans-serif" => self.default_family(0),
      "monospace" => self.default_family(2),
      "serif" => self.default_family(3),
      _ => {
        let name = HSTRING::from(name);
        let collection = self
          .collections()
          .find(|collection| family_index(collection, &name).is_some())?;
        Some(Family {
          name,
          collection: collection.clone(),
        })
      }
    }
  }

  pub(super) fn collections(&self) -> impl Iterator<Item = &IDWriteFontCollection> {
    self.custom.iter().chain(std::iter::once(&self.system))
  }

  fn candidates(&self, style: &Style) -> Vec<Family> {
    let mut families = Vec::new();
    let preferred = if style.family.is_empty() {
      self.default_family(style.font)
    } else {
      self.family(&style.family)
    };
    for family in preferred
      .into_iter()
      .chain(
        style
          .fallbacks
          .split(',')
          .map(str::trim)
          .filter(|name| !name.is_empty())
          .filter_map(|name| self.family(name)),
      )
      .chain(self.default_family(style.font))
    {
      if !families.contains(&family) {
        families.push(family);
      }
    }
    families
  }

  pub(super) fn primary(&self, style: &Style) -> Family {
    self
      .candidates(style)
      .into_iter()
      .next()
      .unwrap_or_else(|| Family {
        name: HSTRING::from("Segoe UI"),
        collection: self.system.clone(),
      })
  }

  pub fn set_families(
    &self,
    layout: &IDWriteTextLayout,
    text: &str,
    range: DWRITE_TEXT_RANGE,
    style: &Style,
  ) -> Result<()> {
    let names = self.candidates(style);
    let Some(primary) = names.first() else {
      return Ok(());
    };
    let minimum = if !style.family.is_empty() || !style.fallbacks.is_empty() {
      primary.bitmap_advance(style)
    } else {
      None
    };
    primary.apply(layout, range, minimum)?;
    if names.len() < 2 || style.fallbacks.is_empty() {
      return Ok(());
    }
    let faces: Vec<_> = names
      .iter()
      .filter_map(|name| Some((name, name.face(style)?)))
      .collect();
    let mut at = range.startPosition;
    let mut from = at;
    let mut active = primary;
    for cluster in text.graphemes(true) {
      let chosen = faces
        .iter()
        .find(|(_, face)| {
          cluster.chars().all(|ch| {
            ch.is_control()
              || matches!(ch, '\u{200c}' | '\u{200d}' | '\u{fe0e}' | '\u{fe0f}')
              || unsafe { face.HasCharacter(ch as u32) }.is_ok_and(|has| has.as_bool())
          })
        })
        .map_or(primary, |(name, _)| *name);
      if chosen != active {
        if active != primary {
          let range = DWRITE_TEXT_RANGE {
            startPosition: from,
            length: at - from,
          };
          active.apply(
            layout,
            range,
            Some(active.bitmap_advance(style).unwrap_or(0.0)),
          )?;
        }
        active = chosen;
        from = at;
      }
      at += cluster.encode_utf16().count() as u32;
    }
    if active != primary {
      let range = DWRITE_TEXT_RANGE {
        startPosition: from,
        length: at - from,
      };
      active.apply(
        layout,
        range,
        Some(active.bitmap_advance(style).unwrap_or(0.0)),
      )?;
    }
    Ok(())
  }
}

#[derive(PartialEq, Eq)]
pub(super) struct Family {
  pub name: HSTRING,
  pub collection: IDWriteFontCollection,
}

impl Family {
  pub(super) fn face(&self, style: &Style) -> Option<IDWriteFont> {
    let index = family_index(&self.collection, &self.name)?;
    unsafe {
      self
        .collection
        .GetFontFamily(index)
        .ok()?
        .GetFirstMatchingFont(
          style.native_weight(),
          DWRITE_FONT_STRETCH_NORMAL,
          style.native_slant(),
        )
        .ok()
    }
  }

  fn bitmap_advance(&self, style: &Style) -> Option<f32> {
    let font = self.face(style)?;
    let face = unsafe { font.CreateFontFace().ok()? };
    embedded::bitmap_advance(&face, style.size)
  }

  fn apply(
    &self,
    layout: &IDWriteTextLayout,
    range: DWRITE_TEXT_RANGE,
    minimum: Option<f32>,
  ) -> Result<()> {
    unsafe {
      layout.SetFontCollection(&self.collection, range)?;
      layout.SetFontFamilyName(&self.name, range)?;
      if let Some(minimum) = minimum {
        // bitmap-only faces can lose their advance when DirectWrite scales a strike.
        layout
          .cast::<IDWriteTextLayout1>()?
          .SetCharacterSpacing(0.0, 0.0, minimum, range)?;
      }
    }
    Ok(())
  }
}
