use std::slice;
use wgpu::*;

use crate::target::Frame;
use crate::{Gpu, State};

const INSTANCE_BYTES: usize = 128;
const EDGE_BYTES: usize = 16;

#[repr(C)]
pub struct Batch {
  pub(crate) start: u32,
  pub(crate) count: u32,
  pub(crate) lcd: u32,
  pub(crate) texture: *const AtlasTexture,
}

pub struct AtlasTexture {
  texture: Texture,
  binding: BindGroup,
  extent: Extent3d,
  channels: u32,
}

pub struct Scene {
  pipeline: RenderPipeline,
  lcd: Option<RenderPipeline>,
  layout: BindGroupLayout,
  binding: BindGroup,
  instances: Buffer,
  edges: Buffer,
  globals: Buffer,
}

fn buffer(device: &Device, name: &str, size: u64, usage: BufferUsages) -> Buffer {
  device.create_buffer(&BufferDescriptor {
    label: Some(name),
    size,
    usage: usage | BufferUsages::COPY_DST,
    mapped_at_creation: false,
  })
}

fn scene_binding(
  device: &Device,
  layout: &BindGroupLayout,
  instances: &Buffer,
  edges: &Buffer,
  globals: &Buffer,
) -> BindGroup {
  device.create_bind_group(&BindGroupDescriptor {
    label: Some("scene buffers"),
    layout,
    entries: &[
      BindGroupEntry { binding: 0, resource: instances.as_entire_binding() },
      BindGroupEntry { binding: 1, resource: edges.as_entire_binding() },
      BindGroupEntry { binding: 2, resource: globals.as_entire_binding() },
    ],
  })
}

fn buffer_entry(
  binding: u32,
  visibility: ShaderStages,
  ty: BufferBindingType,
) -> BindGroupLayoutEntry {
  BindGroupLayoutEntry {
    binding,
    visibility,
    count: None,
    ty: BindingType::Buffer { ty, has_dynamic_offset: false, min_binding_size: None },
  }
}

fn pipeline(
  device: &Device, layout: &PipelineLayout, format: TextureFormat, lcd: bool,
) -> Result<RenderPipeline, wgpu::Error> {
  let style = if lcd { "LCD text" } else { "scene" };
  let normal = include_str!("scene.wgsl");
  let source = if lcd {
    format!("enable dual_source_blending;\n{normal}\n{}", include_str!("lcd.wgsl")).into()
  } else {
    normal.into()
  };
  let mut blend = BlendState::PREMULTIPLIED_ALPHA_BLENDING;
  if lcd { blend.color.dst_factor = BlendFactor::OneMinusSrc1; }
  device.push_error_scope(ErrorFilter::Validation);
  let shader = device.create_shader_module(ShaderModuleDescriptor {
    label: Some(style),
    source: ShaderSource::Wgsl(source),
  });
  let pipeline = device.create_render_pipeline(&RenderPipelineDescriptor {
    label: Some(style),
    layout: Some(layout),
    vertex: VertexState {
      module: &shader, entry_point: Some("vertex"), buffers: &[],
      compilation_options: PipelineCompilationOptions::default(),
    },
    fragment: Some(FragmentState {
      module: &shader,
      entry_point: Some(if lcd { "lcd_fragment" } else { "fragment" }),
      compilation_options: PipelineCompilationOptions::default(),
      targets: &[Some(ColorTargetState {
        format, blend: Some(blend), write_mask: ColorWrites::ALL,
      })],
    }),
    primitive: PrimitiveState::default(),
    depth_stencil: None,
    multisample: MultisampleState::default(),
    multiview: None,
    cache: None,
  });
  match pollster::block_on(device.pop_error_scope()) {
    None => Ok(pipeline),
    Some(error) => Err(error),
  }
}

impl Scene {
  pub(crate) fn new(state: &State, format: TextureFormat) -> Option<Self> {
    let device = &state.device;
    let layout = device.create_bind_group_layout(&BindGroupLayoutDescriptor {
      label: Some("scene layout"),
      entries: &[
        buffer_entry(
          0,
          ShaderStages::VERTEX_FRAGMENT,
          BufferBindingType::Storage { read_only: true },
        ),
        buffer_entry(1, ShaderStages::FRAGMENT, BufferBindingType::Storage { read_only: true }),
        buffer_entry(2, ShaderStages::VERTEX, BufferBindingType::Uniform),
      ],
    });
    let instances = buffer(device, "scene instances", 4096, BufferUsages::STORAGE);
    let edges = buffer(device, "scene edges", 4096, BufferUsages::STORAGE);
    let globals = buffer(device, "scene globals", 16, BufferUsages::UNIFORM);
    let binding = scene_binding(device, &layout, &instances, &edges, &globals);
    let pipeline_layout = device.create_pipeline_layout(&PipelineLayoutDescriptor {
      label: Some("scene pipeline layout"),
      bind_group_layouts: &[&layout, &state.texture_layout],
      push_constant_ranges: &[],
    });
    let lcd = if device.features().contains(Features::DUAL_SOURCE_BLENDING) {
      pipeline(device, &pipeline_layout, format, true)
        .inspect_err(|error| eprintln!("wgpu LCD text: {error}")).ok()
    } else { None };
    let pipeline = pipeline(device, &pipeline_layout, format, false)
      .inspect_err(|error| eprintln!("wgpu scene: {error}")).ok()?;
    Some(Self { pipeline, lcd, layout, binding, instances, edges, globals })
  }

  pub(crate) fn supports_lcd(&self) -> bool {
    self.lcd.is_some()
  }

  fn upload(&mut self, state: &State, items: &[u8], edges: &[u8], width: f32, height: f32) -> bool {
    let limit = u64::from(state.device.limits().max_storage_buffer_binding_size);
    let item_bytes = items.len() as u64;
    let edge_bytes = edges.len() as u64;
    if item_bytes > limit || edge_bytes > limit {
      eprintln!("wgpu scene exceeds the device's storage buffer limit");
      return false;
    }
    let mut changed = false;
    if item_bytes > self.instances.size() {
      self.instances = buffer(
        &state.device,
        "scene instances",
        item_bytes.next_power_of_two().min(limit),
        BufferUsages::STORAGE,
      );
      changed = true;
    }
    if edge_bytes > self.edges.size() {
      self.edges = buffer(
        &state.device,
        "scene edges",
        edge_bytes.next_power_of_two().min(limit),
        BufferUsages::STORAGE,
      );
      changed = true;
    }
    if changed {
      self.binding =
        scene_binding(&state.device, &self.layout, &self.instances, &self.edges, &self.globals);
    }
    state.queue.write_buffer(&self.instances, 0, items);
    if !edges.is_empty() {
      state.queue.write_buffer(&self.edges, 0, edges);
    }
    let mut globals = [0u8; 16];
    globals[..4].copy_from_slice(&width.to_ne_bytes());
    globals[4..8].copy_from_slice(&height.to_ne_bytes());
    state.queue.write_buffer(&self.globals, 0, &globals);
    true
  }
}

unsafe fn borrowed<'a, T>(data: *const T, count: usize) -> &'a [T] {
  if count == 0 { &[] } else { unsafe { slice::from_raw_parts(data, count) } }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxg_draw(
  gpu: &Gpu,
  frame: &mut Frame,
  scene: &mut Scene,
  logical_w: f32,
  logical_h: f32,
  alpha: f32,
  items: *const u8,
  item_count: u32,
  edges: *const u8,
  edge_count: u32,
  batches: *const Batch,
  batch_count: u32,
) -> bool {
  let Some(state) = gpu.state.get() else { return false };
  let items = unsafe { borrowed(items, item_count as usize * INSTANCE_BYTES) };
  let edges = unsafe { borrowed(edges, edge_count as usize * EDGE_BYTES) };
  let batches = unsafe { borrowed(batches, batch_count as usize) };
  if !items.is_empty() && !scene.upload(state, items, edges, logical_w, logical_h) {
    return false;
  }
  let mut encoder =
    state.device.create_command_encoder(&CommandEncoderDescriptor { label: Some("scene") });
  {
    let mut pass = encoder.begin_render_pass(&RenderPassDescriptor {
      label: Some("scene"),
      depth_stencil_attachment: None,
      timestamp_writes: None,
      occlusion_query_set: None,
      color_attachments: &[Some(RenderPassColorAttachment {
        view: &frame.view,
        depth_slice: None,
        resolve_target: None,
        ops: Operations {
          load: LoadOp::Clear(Color { r: 0.0, g: 0.0, b: 0.0, a: f64::from(alpha) }),
          store: StoreOp::Store,
        },
      })],
    });
    if !batches.is_empty() {
      pass.set_pipeline(&scene.pipeline);
      pass.set_bind_group(0, &scene.binding, &[]);
      let mut using_lcd = false;
      for batch in batches {
        let lcd = batch.lcd != 0 && alpha == 1.0 && scene.supports_lcd();
        if lcd != using_lcd {
          pass.set_pipeline(if lcd { scene.lcd.as_ref().unwrap() } else { &scene.pipeline });
          using_lcd = lcd;
        }
        let texture = unsafe { &*batch.texture };
        pass.set_bind_group(1, &texture.binding, &[]);
        pass.draw(0..6, batch.start..batch.start + batch.count);
      }
    }
  }
  state.queue.submit([encoder.finish()]);
  if let Some(surface) = frame.surface.take() {
    surface.present();
  }
  true
}

#[unsafe(no_mangle)]
pub extern "C" fn mxg_texture(
  gpu: &Gpu,
  width: u32,
  height: u32,
  channels: u32,
) -> *mut AtlasTexture {
  let Some(state) = gpu.state.get() else { return std::ptr::null_mut() };
  let format = match channels {
    1 => TextureFormat::R8Unorm,
    4 => TextureFormat::Rgba8Unorm,
    _ => return std::ptr::null_mut(),
  };
  let limit = state.device.limits().max_texture_dimension_2d;
  if width == 0 || height == 0 || width > limit || height > limit {
    return std::ptr::null_mut();
  }
  let extent = Extent3d { width, height, depth_or_array_layers: 1 };
  let texture = state.device.create_texture(&TextureDescriptor {
    label: Some("atlas texture"),
    size: extent,
    mip_level_count: 1,
    sample_count: 1,
    dimension: TextureDimension::D2,
    format,
    view_formats: &[],
    usage: TextureUsages::COPY_DST | TextureUsages::TEXTURE_BINDING,
  });
  let view = texture.create_view(&TextureViewDescriptor::default());
  let binding = state.device.create_bind_group(&BindGroupDescriptor {
    label: Some("atlas texture"),
    layout: &state.texture_layout,
    entries: &[
      BindGroupEntry { binding: 0, resource: BindingResource::TextureView(&view) },
      BindGroupEntry { binding: 1, resource: BindingResource::Sampler(&state.sampler) },
    ],
  });
  Box::into_raw(Box::new(AtlasTexture { texture, binding, extent, channels }))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxg_texture_free(texture: *mut AtlasTexture) {
  if !texture.is_null() {
    drop(unsafe { Box::from_raw(texture) });
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxg_texture_write(gpu: &Gpu, atlas: &AtlasTexture, pixels: *const u8) {
  let stride = atlas.extent.width * atlas.channels;
  let bytes = unsafe { borrowed(pixels, (stride * atlas.extent.height) as usize) };
  write_texture(gpu, atlas, bytes, stride);
}

pub(crate) fn write_texture(gpu: &Gpu, atlas: &AtlasTexture, bytes: &[u8], stride: u32) {
  let Some(state) = gpu.state.get() else { return };
  state.queue.write_texture(
    atlas.texture.as_image_copy(),
    bytes,
    TexelCopyBufferLayout { offset: 0, bytes_per_row: Some(stride), rows_per_image: None },
    atlas.extent,
  );
}
