use super::{Canvas, Instance, color};
use std::ffi::c_void;
use std::mem::MaybeUninit;
use std::slice;

type Edge = [f32; 4];

#[repr(C)]
struct PathTile {
  bounds: [f32; 4],
  start: u32,
  count: u32,
  winding: i32,
}

struct PathDraw {
  frame: *mut Canvas,
  item: Instance,
  start: u32,
  rule: u32,
}

unsafe extern "C" {
  fn mx_path_tile_budget() -> usize;
  fn mx_path_tile(
    edges: *const Edge, count: usize, rect: *const f32, clip: *const f32,
    half_stroke: f32, scale: f32, rule: i32, budget: *mut usize, context: *mut c_void,
    emit: extern "C" fn(*mut c_void, *const PathTile, usize, *const Edge, usize),
  ) -> i32;
  fn mx_scene_quad(
    output: *mut Instance, x: f32, y: f32, w: f32, h: f32,
    cx: f32, cy: f32, cw: f32, ch: f32, first: u32, second: u32,
    radius: f32, border: f32, stroke: u32, opacity: f32, mode: i32,
  ) -> bool;
  fn mx_scene_shape(output: *mut Instance, input: *const ShapePaint);
  fn mx_scene_text_decoration(
    scale: f32, x: f32, y: f32, width: f32, cx: f32, cy: f32, cw: f32, ch: f32,
    rgba: u32, thickness: f32, opacity: f32, wavy: i32, exclusions: *const c_void,
    count: usize, context: *mut c_void, emit: extern "C" fn(*mut c_void, *const Instance),
  );
}

pub(crate) fn path_tile_budget() -> usize {
  unsafe { mx_path_tile_budget() }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_layer_begin(frame: *mut Canvas) {
  if let Some(frame) = unsafe { frame.as_mut() } {
    unsafe { &mut *frame.renderer }.begin_layer();
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_layer_end(frame: *mut Canvas) {
  if let Some(frame) = unsafe { frame.as_mut() } {
    unsafe { &mut *frame.renderer }.end_layer();
  }
}

#[repr(C)]
pub struct ShapePaint {
  rect: [f32; 4],
  clip: [f32; 4],
  first: [f32; 4],
  second: [f32; 4],
  values: [f32; 4],
  stroke: [f32; 4],
  radius: f32,
  border: f32,
  mode: i32,
}

const _: () = assert!(std::mem::size_of::<ShapePaint>() == 108);

#[repr(C)]
pub struct QuadOutline {
  radii: [f32; 4],
  widths: [f32; 4],
  dashed: i32,
}

const _: () = assert!(std::mem::size_of::<QuadOutline>() == 36);

#[repr(C)]
pub struct NativeBoxShadow {
  area: [f32; 4],
  shape: [f32; 4],
  mask: [f32; 4],
  color: [f32; 4],
  shape_radii: [f32; 4],
  mask_radii: [f32; 4],
  blur_geometry: [f32; 4],
  blur_radii: [f32; 4],
  blur_powers: [f32; 4],
  blur_weights: [f32; 4],
  blur: f32,
  mode: i32,
}

const _: () = assert!(std::mem::size_of::<NativeBoxShadow>() == 168);

impl ShapePaint {
  fn instance(&self) -> Instance {
    let mut item = MaybeUninit::uninit();
    unsafe {
      mx_scene_shape(item.as_mut_ptr(), self);
      item.assume_init()
    }
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_fill_quad(frame: *mut Canvas, shape: *const ShapePaint) {
  let (Some(frame), Some(shape)) = (unsafe { (frame.as_mut(), shape.as_ref()) }) else {
    return;
  };
  if shape.rect[2] <= 0.0 || shape.rect[3] <= 0.0 || shape.clip[2] <= 0.0 || shape.clip[3] <= 0.0 {
    return;
  }
  unsafe { &mut *frame.renderer }.append(shape.instance(), None);
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_outline_quad(
  frame: *mut Canvas, shape: *const ShapePaint, outline: *const QuadOutline,
) {
  let (Some(frame), Some(shape), Some(outline)) =
    (unsafe { (frame.as_mut(), shape.as_ref(), outline.as_ref()) })
  else {
    return;
  };
  if shape.rect[2] <= 0.0 || shape.rect[3] <= 0.0 || shape.clip[2] <= 0.0 || shape.clip[3] <= 0.0 {
    return;
  }
  let renderer = unsafe { &mut *frame.renderer };
  let mut item = shape.instance();
  if item.first[3] <= 0.0 && item.second[3] <= 0.0 && item.stroke[3] <= 0.0 {
    return;
  }
  // the frame's vector buffer also holds the two vectors for a styled quad
  let start = renderer.edges.len() as u32;
  renderer.edges.extend([outline.radii, outline.widths]);
  item.params[3] = 8.0;
  item.links = [start, u32::from(outline.dashed != 0), 0, 0];
  renderer.append(item, None);
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_quad(
  frame: *mut Canvas,
  x: f32,
  y: f32,
  w: f32,
  h: f32,
  cx: f32,
  cy: f32,
  cw: f32,
  ch: f32,
  first: u32,
  second: u32,
  radius: f32,
  border: f32,
  stroke: u32,
  opacity: f32,
  axis: i32,
) {
  let Some(frame) = (unsafe { frame.as_mut() }) else {
    return;
  };
  let mut item = MaybeUninit::uninit();
  unsafe {
    if mx_scene_quad(item.as_mut_ptr(), x, y, w, h, cx, cy, cw, ch, first, second,
      radius, border, stroke, opacity, axis)
    {
      (&mut *frame.renderer).append(item.assume_init(), None);
    }
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_box_shadow(frame: *mut Canvas, shadow: *const NativeBoxShadow) {
  let (Some(frame), Some(shadow)) = (unsafe { (frame.as_mut(), shadow.as_ref()) }) else {
    return;
  };
  if shadow.area[2] <= 0.0 || shadow.area[3] <= 0.0 || shadow.color[3] <= 0.0 {
    return;
  }
  let renderer = unsafe { &mut *frame.renderer };
  let mut mask = 0;
  if shadow.mode == 1 {
    mask = renderer.edges.len() as u32;
    renderer.edges.push(shadow.mask);
  }
  let mut blur = 0;
  if shadow.mode != 2 && shadow.blur > 0.0 && shadow.shape[2] > 0.0 && shadow.shape[3] > 0.0 {
    blur = renderer.edges.len() as u32;
    renderer.edges.extend([shadow.blur_geometry, shadow.blur_radii, shadow.blur_powers, shadow.blur_weights]);
  }
  renderer.append(
    Instance {
      rect: shadow.area,
      clip: shadow.area,
      first: shadow.color,
      second: shadow.shape,
      stroke: shadow.mask_radii,
      uv: shadow.shape_radii,
      params: [0.0, shadow.blur, shadow.mode as f32, 11.0],
      links: [mask, blur, 0, 0],
    },
    None,
  );
}

extern "C" fn append_decoration(context: *mut c_void, item: *const Instance) {
  let frame = context.cast::<Canvas>();
  unsafe { (&mut *(*frame).renderer).append(item.read_unaligned(), None) };
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_text_decoration(
  frame: *mut Canvas, x: f32, y: f32, width: f32, cx: f32, cy: f32,
  cw: f32, ch: f32, rgba: u32, thickness: f32, opacity: f32, wavy: i32,
) {
  unsafe {
    mxp_text_decoration_excluding(frame, x, y, width, cx, cy, cw, ch, rgba, thickness,
      opacity, wavy, std::ptr::null(), 0);
  }
}

#[unsafe(no_mangle)]
pub(crate) unsafe extern "C" fn mxp_text_decoration_excluding(
  frame: *mut Canvas, x: f32, y: f32, width: f32, cx: f32, cy: f32,
  cw: f32, ch: f32, rgba: u32, thickness: f32, opacity: f32, wavy: i32,
  exclusions: *const c_void, count: usize,
) {
  if frame.is_null() { return; }
  unsafe {
    mx_scene_text_decoration((*frame).scale, x, y, width, cx, cy, cw, ch, rgba,
      thickness, opacity, wavy, exclusions, count, frame.cast(), append_decoration);
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_path_begin(frame: *mut Canvas) -> u32 {
  unsafe { frame.as_ref() }.map_or(0, |frame| unsafe { &*frame.renderer }.edges.len() as u32)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_path_edge(
  frame: *mut Canvas,
  x: f32,
  y: f32,
  next_x: f32,
  next_y: f32,
) {
  if let Some(frame) = unsafe { frame.as_mut() } {
    unsafe { &mut *frame.renderer }
      .edges
      .push([x, y, next_x, next_y]);
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_path_end(
  frame: *mut Canvas,
  start: u32,
  x: f32,
  y: f32,
  w: f32,
  h: f32,
  cx: f32,
  cy: f32,
  cw: f32,
  ch: f32,
  first: u32,
  second: u32,
  stroke: u32,
  border: f32,
  opacity: f32,
  axis: i32,
  rule: i32,
) {
  let Some(frame) = (unsafe { frame.as_mut() }) else {
    return;
  };
  if opacity <= 0.0 {
    return;
  }
  let item = Instance {
    rect: [x, y, w, h],
    clip: [cx, cy, cw, ch],
    first: color(first, opacity),
    second: color(second, opacity),
    stroke: color(stroke, opacity),
    params: [0.0, border, axis as f32, 3.0],
    ..Instance::default()
  };
  append_path(frame, start, item, rule);
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxp_fill_path(
  frame: *mut Canvas, start: u32, shape: *const ShapePaint, rule: i32,
) {
  let (Some(frame), Some(shape)) = (unsafe { (frame.as_mut(), shape.as_ref()) }) else {
    return;
  };
  append_path(frame, start, shape.instance(), rule);
}

fn append_path(frame: &mut Canvas, start: u32, mut item: Instance, rule: i32) {
  let renderer = frame.renderer;
  let end = unsafe { (*renderer).edges.len() as u32 };
  if end <= start || item.clip[2] <= 0.0 || item.clip[3] <= 0.0 {
    return;
  }
  let half_stroke = item.params[1] / 2.0;
  let margin = half_stroke + 1.0;
  let [x, y, w, h] = item.rect;
  item.rect = [x - margin, y - margin, w + 2.0 * margin, h + 2.0 * margin];
  item.params = [0.0, half_stroke, item.params[2], 3.0];
  item.links = [start, end - start, rule as u32, 0];
  let mut budget = unsafe { (*renderer).path_budget };
  let scale = frame.scale;
  let mut draw = PathDraw { frame, item, start, rule: rule as u32 };
  let tiled = unsafe {
    let edges = (*renderer).edges.as_ptr().add(start as usize);
    mx_path_tile(edges, (end - start) as usize, item.rect.as_ptr(), item.clip.as_ptr(),
      half_stroke, scale, rule, &mut budget, (&mut draw as *mut PathDraw).cast(), append_tiles)
  };
  let renderer = unsafe { &mut *renderer };
  renderer.path_budget = budget;
  if tiled == 0 {
    renderer.append(item, None);
  }
}

extern "C" fn append_tiles(
  context: *mut c_void, tiles: *const PathTile, count: usize, edges: *const Edge, edge_count: usize,
) {
  let draw = unsafe { &*context.cast::<PathDraw>() };
  let renderer = unsafe { &mut *(*draw.frame).renderer };
  renderer.edges.truncate(draw.start as usize);
  if edge_count != 0 {
    renderer.edges.extend_from_slice(unsafe { slice::from_raw_parts(edges, edge_count) });
  }
  if count == 0 { return; }
  let tiles = unsafe { slice::from_raw_parts(tiles, count) };
  let mut item = draw.item;
  item.params[0] = 1.0;
  for tile in tiles {
    // the tile bounds already include the original clip
    item.clip = tile.bounds;
    item.links = [draw.start + tile.start, tile.count, draw.rule, tile.winding as u32];
    renderer.append(item, None);
  }
}
