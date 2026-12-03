use resvg::{
  tiny_skia::{Color, PixmapMut, Transform},
  usvg,
};

unsafe extern "C" {
  #[cfg(any(windows, target_os = "linux"))]
  fn mx_svg_visible(rect: *const f32, clip: *const f32, transform: *const f32) -> bool;
  #[cfg(any(windows, target_os = "linux", target_arch = "wasm32"))]
  fn mx_svg_size(
    width: f32, height: f32, scale: f32, transform: *const f32, dimensions: *mut u32,
  );
  fn mx_svg_viewport(fit: i32, width: f32, height: f32, viewport: *mut f32);
  fn mx_svg_raster_fit(
    width: u32, height: u32, fit: i32, viewport: *const f32,
    source_width: f32, source_height: f32, placement: *mut f32,
  );
}

#[cfg(any(windows, target_os = "linux"))]
pub(crate) fn visible(rect: [f32; 4], clip: [f32; 4], transform: Option<&[f32; 6]>) -> bool {
  let transform = transform.map_or(std::ptr::null(), |matrix| matrix.as_ptr());
  unsafe { mx_svg_visible(rect.as_ptr(), clip.as_ptr(), transform) }
}

#[cfg(any(windows, target_os = "linux", target_arch = "wasm32"))]
pub(crate) fn size(width: f32, height: f32, scale: f32, transform: Option<&[f32; 6]>) -> (u32, u32) {
  let transform = transform.map_or(std::ptr::null(), |matrix| matrix.as_ptr());
  let mut dimensions = [0; 2];
  unsafe { mx_svg_size(width, height, scale, transform, dimensions.as_mut_ptr()); }
  (dimensions[0], dimensions[1])
}

pub(crate) fn intrinsic_viewport(fit: i32, width: f32, height: f32) -> [f32; 2] {
  let mut viewport = [0.0; 2];
  unsafe { mx_svg_viewport(fit, width, height, viewport.as_mut_ptr()); }
  viewport
}

pub(crate) fn raster(
  tree: &usvg::Tree, width: u32, height: u32, fit: i32, viewport: [f32; 2], bytes: &mut [u8],
) -> bool {
  let Some(mut pixmap) = PixmapMut::from_bytes(bytes, width, height) else {
    return false;
  };
  let size = tree.size();
  let mut placement = [0.0; 4];
  unsafe {
    mx_svg_raster_fit(width, height, fit, viewport.as_ptr(), size.width(), size.height(), placement.as_mut_ptr());
  }
  let [sx, sy, dx, dy] = placement;
  pixmap.fill(Color::TRANSPARENT);
  resvg::render(
    tree,
    Transform::from_row(sx, 0.0, 0.0, sy, dx, dy),
    &mut pixmap,
  );
  true
}
