use super::embedded;
use std::ffi::c_void;
use std::slice;
use windows::Win32::Graphics::DirectWrite::*;
use windows::core::{BOOL, IUnknown, Interface, Ref, Result, implement};

#[implement()]
struct Marker;

pub(super) struct ColorMark {
  pub marker: IUnknown,
  rgba: u32,
}

// the marker is an immutable IUnknown with atomic reference counting.
unsafe impl Send for ColorMark {}
unsafe impl Sync for ColorMark {}

impl ColorMark {
  pub fn new(rgba: u32) -> Self {
    Self {
      marker: Marker.into(),
      rgba,
    }
  }
}

pub(super) struct Glyph {
  pub face: IDWriteFontFace,
  pub size: f32,
  pub x: f32,
  pub y: f32,
  pub index: u16,
  pub rgba: Option<u32>,
  pub color: bool,
  pub bitmap: bool,
}

pub(super) struct Placement {
  pub cluster: Option<(u32, u32)>,
  pub advance: f32,
  pub rtl: bool,
}

struct Capture<'a> {
  glyphs: Vec<Glyph>,
  colors: &'a [ColorMark],
  placement: Option<Vec<Placement>>,
}

fn clusters(description: &DWRITE_GLYPH_RUN_DESCRIPTION, count: usize) -> Vec<Option<(u32, u32)>> {
  let mut ranges = vec![None::<(u32, u32)>; count];
  if description.clusterMap.is_null() || description.stringLength == 0 {
    return ranges;
  }
  let map =
    unsafe { slice::from_raw_parts(description.clusterMap, description.stringLength as usize) };
  for (index, &glyph) in map.iter().enumerate() {
    if let Some(range) = ranges.get_mut(glyph as usize) {
      let start = description.textPosition.saturating_add(index as u32);
      let end = start.saturating_add(1);
      *range = Some(range.map_or((start, end), |(first, _)| (first, end)));
    }
  }
  let mut cluster = None;
  for range in &mut ranges {
    cluster = range.or(cluster);
    *range = cluster;
  }
  ranges
}

#[implement(IDWriteTextRenderer)]
struct Painter;

impl IDWritePixelSnapping_Impl for Painter_Impl {
  fn IsPixelSnappingDisabled(&self, _: *const c_void) -> Result<BOOL> {
    Ok(true.into())
  }

  fn GetCurrentTransform(&self, _: *const c_void, transform: *mut DWRITE_MATRIX) -> Result<()> {
    unsafe {
      transform.write(DWRITE_MATRIX {
        m11: 1.0,
        m22: 1.0,
        ..DWRITE_MATRIX::default()
      })
    };
    Ok(())
  }

  fn GetPixelsPerDip(&self, _: *const c_void) -> Result<f32> {
    Ok(1.0)
  }
}

impl IDWriteTextRenderer_Impl for Painter_Impl {
  fn DrawGlyphRun(
    &self,
    context: *const c_void,
    x: f32,
    y: f32,
    _: DWRITE_MEASURING_MODE,
    glyph_run: *const DWRITE_GLYPH_RUN,
    description: *const DWRITE_GLYPH_RUN_DESCRIPTION,
    effect: Ref<IUnknown>,
  ) -> Result<()> {
    let capture = unsafe { &mut *context.cast_mut().cast::<Capture>() };
    let run = unsafe { &*glyph_run };
    let count = run.glyphCount as usize;
    let Some(face) = run.fontFace.as_ref() else {
      return Ok(());
    };
    if count == 0 || run.glyphIndices.is_null() || run.glyphAdvances.is_null() {
      return Ok(());
    }
    let indices = unsafe { slice::from_raw_parts(run.glyphIndices, count) };
    let advances = unsafe { slice::from_raw_parts(run.glyphAdvances, count) };
    let offsets = (!run.glyphOffsets.is_null())
      .then(|| unsafe { slice::from_raw_parts(run.glyphOffsets, count) });
    let rgba = effect.as_ref().and_then(|effect| {
      capture
        .colors
        .iter()
        .find(|mark| mark.marker.as_raw() == effect.as_raw())
        .map(|mark| mark.rgba)
    });
    let rtl = run.bidiLevel & 1 == 1;
    let color = face
      .cast::<IDWriteFontFace2>()
      .is_ok_and(|face| unsafe { face.IsColorFont() }.as_bool());
    let bitmap = embedded::bitmap_font(face);
    let ranges = if capture.placement.is_some() {
      unsafe { description.as_ref() }.map(|description| clusters(description, count))
    } else {
      None
    };
    let mut pen = x;
    for (index, (&glyph, &advance)) in indices.iter().zip(advances).enumerate() {
      let offset = offsets.map_or_else(DWRITE_GLYPH_OFFSET::default, |offsets| offsets[index]);
      if rtl {
        pen -= advance;
      }
      capture.glyphs.push(Glyph {
        face: face.clone(),
        size: run.fontEmSize,
        x: if rtl {
          pen - offset.advanceOffset
        } else {
          pen + offset.advanceOffset
        },
        y: y - offset.ascenderOffset,
        index: glyph,
        rgba,
        color,
        bitmap,
      });
      if let Some(placement) = &mut capture.placement {
        let cluster = ranges.as_ref().and_then(|ranges| ranges[index]);
        placement.push(Placement {
          cluster,
          advance,
          rtl,
        });
      }
      if !rtl {
        pen += advance;
      }
    }
    Ok(())
  }

  fn DrawUnderline(
    &self,
    _: *const c_void,
    _: f32,
    _: f32,
    _: *const DWRITE_UNDERLINE,
    _: Ref<IUnknown>,
  ) -> Result<()> {
    Ok(())
  }

  fn DrawStrikethrough(
    &self,
    _: *const c_void,
    _: f32,
    _: f32,
    _: *const DWRITE_STRIKETHROUGH,
    _: Ref<IUnknown>,
  ) -> Result<()> {
    Ok(())
  }

  fn DrawInlineObject(
    &self,
    _: *const c_void,
    _: f32,
    _: f32,
    _: Ref<IDWriteInlineObject>,
    _: BOOL,
    _: BOOL,
    _: Ref<IUnknown>,
  ) -> Result<()> {
    Ok(())
  }
}

fn collect<'a>(layout: &IDWriteTextLayout, colors: &'a [ColorMark], inspect: bool) -> Capture<'a> {
  let renderer: IDWriteTextRenderer = Painter.into();
  let mut capture = Capture {
    glyphs: Vec::new(),
    colors,
    placement: inspect.then(Vec::new),
  };
  let context = std::ptr::from_mut(&mut capture).cast::<c_void>();
  if unsafe { layout.Draw(Some(context), &renderer, 0.0, 0.0) }.is_err() {
    capture.glyphs.clear();
    if let Some(placement) = &mut capture.placement {
      placement.clear();
    }
  }
  capture
}

pub(super) fn capture(layout: &IDWriteTextLayout, colors: &[ColorMark]) -> Vec<Glyph> {
  collect(layout, colors, false).glyphs
}

pub(super) fn geometry(layout: &IDWriteTextLayout) -> (Vec<Glyph>, Vec<Placement>) {
  let capture = collect(layout, &[], true);
  (capture.glyphs, capture.placement.unwrap_or_default())
}
