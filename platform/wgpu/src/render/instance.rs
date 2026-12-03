use std::{mem::MaybeUninit, ptr};

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct Instance {
  pub rect: [f32; 4],
  pub clip: [f32; 4],
  pub first: [f32; 4],
  pub second: [f32; 4],
  pub stroke: [f32; 4],
  pub params: [f32; 4],
  pub uv: [f32; 4],
  pub links: [u32; 4],
}

impl Instance {
  pub(crate) fn is_lcd(&self) -> bool { self.params[3] == 12.0 }
}
const _: () = assert!(std::mem::size_of::<Instance>() == 128);

pub fn color(rgba: u32, opacity: f32) -> [f32; 4] {
  let [r, g, b, a] = rgba.to_be_bytes();
  [
    f32::from(r) / 255.0,
    f32::from(g) / 255.0,
    f32::from(b) / 255.0,
    f32::from(a) / 255.0 * opacity,
  ]
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct SurfacePaint {
  pub rect: [f32; 4],
  pub clip: [f32; 4],
  pub radius: f32,
  pub opacity: f32,
  pub fit: i32,
  pub grayscale: i32,
  pub corner_radii: [f32; 4],
}
const _: () = assert!(std::mem::size_of::<SurfacePaint>() == 64);

unsafe extern "C" {
  fn mx_scene_image_visible(style: *const SurfacePaint) -> bool;
  fn mx_scene_image(
    output: *mut Instance, style: *const SurfacePaint, width: u32, height: u32,
  );
  fn mx_scene_svg(
    output: *mut Instance, style: *const SurfacePaint, tinted: bool, tint: u32,
    transform: *const f32,
  );
}

impl SurfacePaint {
  pub fn visible(&self) -> bool {
    unsafe { mx_scene_image_visible(self) }
  }

  pub fn instance(&self, width: u32, height: u32) -> Instance {
    let mut item = MaybeUninit::uninit();
    unsafe {
      mx_scene_image(item.as_mut_ptr(), self, width, height);
      item.assume_init()
    }
  }

  pub fn svg_instance(&self, tint: Option<u32>, transform: Option<&[f32; 6]>) -> Instance {
    let mut item = MaybeUninit::uninit();
    let transform = transform.map_or(ptr::null(), |values| values.as_ptr());
    unsafe {
      mx_scene_svg(item.as_mut_ptr(), self, tint.is_some(), tint.unwrap_or(0), transform);
      item.assume_init()
    }
  }
}
