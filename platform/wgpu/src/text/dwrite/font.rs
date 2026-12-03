use super::super::{
  Style,
  registry::{FontMetrics, GlyphMetrics},
};
use super::{
  family::{family_name, localized_name},
  glyph::design_metrics,
};
use std::collections::BTreeSet;
use std::ffi::CString;
use std::sync::Arc;
use windows::Win32::{Foundation::E_FAIL, Graphics::DirectWrite::*};
use windows::core::{BOOL, HSTRING, Interface, Result};

pub(in crate::text) type System = Option<Fonts>;

pub(in crate::text) struct Fonts {
  pub factory: IDWriteFactory5,
  pub(super) system: IDWriteFontCollection,
  pub(super) custom: Option<IDWriteFontCollection>,
  pub locale: HSTRING,
  loader: IDWriteInMemoryFontFileLoader,
  files: Vec<IDWriteFontFile>,
}

pub(in crate::text) fn system() -> System {
  match Fonts::new() {
    Ok(fonts) => Some(fonts),
    Err(error) => {
      eprintln!("Moxy UI: could not initialize DirectWrite: {error}");
      None
    }
  }
}

impl Fonts {
  fn new() -> Result<Self> {
    let factory: IDWriteFactory5 = unsafe { DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED)? };
    let loader = unsafe { factory.CreateInMemoryFontFileLoader()? };
    let mut collection = None;
    unsafe { factory.GetSystemFontCollection(false, &mut collection, false)? };
    let collection = collection.ok_or(windows::core::Error::from_hresult(E_FAIL))?;
    unsafe { factory.RegisterFontFileLoader(&loader)? };
    let locale = HSTRING::from(sys_locale::get_locale().as_deref().unwrap_or("en-US"));
    Ok(Self {
      factory,
      system: collection.into(),
      custom: None,
      locale,
      loader,
      files: Vec::new(),
    })
  }

  fn add_file(&mut self, bytes: &[u8]) -> Result<bool> {
    let Ok(length) = u32::try_from(bytes.len()) else {
      return Ok(false);
    };
    let faces = ttf_parser::fonts_in_collection(bytes).unwrap_or(1);
    if faces as usize > bytes.len() / 4
      || !(0..faces).any(|index| ttf_parser::Face::parse(bytes, index).is_ok())
    {
      return Ok(false);
    }
    unsafe {
      // a null owner asks DirectWrite to make its own copy.
      let file = self.loader.CreateInMemoryFontFileReference(
        &self.factory,
        bytes.as_ptr().cast(),
        length,
        None,
      )?;
      let mut supported = BOOL(0);
      let mut file_type = DWRITE_FONT_FILE_TYPE::default();
      let mut count = 0;
      file.Analyze(&mut supported, &mut file_type, None, &mut count)?;
      if !supported.as_bool() || count == 0 {
        return Ok(false);
      }
      let builder = self.factory.CreateFontSetBuilder()?;
      for file in self.files.iter().chain(std::iter::once(&file)) {
        builder.AddFontFile(file)?;
      }
      let set = builder.CreateFontSet()?;
      let collection = self.factory.CreateFontCollectionFromFontSet(&set)?;
      self.custom = Some(collection.into());
      self.files.push(file);
    }
    Ok(true)
  }
}

impl Drop for Fonts {
  fn drop(&mut self) {
    let _ = unsafe { self.factory.UnregisterFontFileLoader(&self.loader) };
  }
}

impl Style {
  pub fn native_weight(&self) -> DWRITE_FONT_WEIGHT {
    DWRITE_FONT_WEIGHT(i32::from(self.weight()))
  }

  pub fn native_slant(&self) -> DWRITE_FONT_STYLE {
    match self.slant() {
      1 => DWRITE_FONT_STYLE_ITALIC,
      2 => DWRITE_FONT_STYLE_OBLIQUE,
      _ => DWRITE_FONT_STYLE_NORMAL,
    }
  }
}

pub(in crate::text) fn register(fonts: &mut System, bytes: &Arc<Vec<u8>>) -> bool {
  fonts
    .as_mut()
    .is_some_and(|fonts| fonts.add_file(bytes).unwrap_or(false))
}

pub(in crate::text) fn families(fonts: &System) -> BTreeSet<CString> {
  let Some(fonts) = fonts else {
    return BTreeSet::new();
  };
  fonts
    .collections()
    .flat_map(|collection| {
      (0..unsafe { collection.GetFontFamilyCount() })
        .filter_map(|index| family_name(collection, index, &fonts.locale))
    })
    .filter_map(|name| CString::new(name.to_string_lossy()).ok())
    .collect()
}

pub(in crate::text) fn metrics(fonts: &mut System, style: &Style) -> Option<FontMetrics> {
  let fonts = fonts.as_ref()?;
  let face = fonts.primary(style).face(style)?;
  let face = unsafe { face.CreateFontFace().ok()? };
  face_metrics(&face, style.size)
}

fn face_metrics(face: &IDWriteFontFace, size: f32) -> Option<FontMetrics> {
  let native = native_metrics(face);
  let units = i32::from(native.designUnitsPerEm);
  if units == 0 {
    return None;
  }
  let scale = size / units as f32;
  Some(FontMetrics {
    ascent: f32::from(native.ascent) * scale,
    descent: f32::from(native.descent) * scale,
    leading: f32::from(native.lineGap.max(0)) * scale,
    cap_height: f32::from(native.capHeight) * scale,
    x_height: f32::from(native.xHeight) * scale,
    units_per_em: units,
  })
}

fn native_metrics(face: &IDWriteFontFace) -> DWRITE_FONT_METRICS {
  let mut metrics = DWRITE_FONT_METRICS::default();
  unsafe { face.GetMetrics(&mut metrics) };
  metrics
}

pub(in crate::text) struct ResolvedFace {
  face: IDWriteFontFace,
  pub family: CString,
}

impl PartialEq for ResolvedFace {
  fn eq(&self, other: &Self) -> bool {
    self.face == other.face
      || self
        .face
        .cast::<IDWriteFontFace5>()
        .is_ok_and(|face| unsafe { face.Equals(&other.face).as_bool() })
  }
}

pub(in crate::text) fn resolve(fonts: &mut System, style: &Style) -> Option<ResolvedFace> {
  let fonts = fonts.as_ref()?;
  let font = fonts.primary(style).face(style)?;
  let (face, names) = unsafe {
    (
      font.CreateFontFace().ok()?,
      font.GetFontFamily().ok()?.GetFamilyNames().ok()?,
    )
  };
  let name = localized_name(&names, &fonts.locale)?;
  Some(ResolvedFace {
    face,
    family: CString::new(name.to_string_lossy()).ok()?,
  })
}

impl ResolvedFace {
  pub fn metrics(&self, size: f32) -> Option<FontMetrics> {
    face_metrics(&self.face, size)
  }

  pub fn glyph(&self, scalar: char, size: f32) -> Option<GlyphMetrics> {
    let scalar = scalar as u32;
    let mut glyph = 0;
    unsafe { self.face.GetGlyphIndices(&scalar, 1, &mut glyph).ok()? };
    if glyph == 0 {
      return None;
    }
    design_metrics(&self.face, glyph, size)
  }
}
