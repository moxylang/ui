pub mod render;
#[cfg(windows)]
mod composition;
mod layers;
pub use target::{mxg_acquire, mxg_frame_free, mxg_offscreen, mxg_readback, mxg_target_free};
mod scene;
mod target;
mod text;
#[cfg(windows)]
pub use text::{TextCell, TextGeometry, rich_text_geometry, text_geometry};

use std::cell::OnceCell;
use wgpu::*;

use scene::Scene;
use target::Target;

pub struct Gpu {
  instance: Instance,
  state: OnceCell<State>,
  #[cfg(windows)]
  composition: OnceCell<Option<composition::Device>>,
}

pub(crate) struct State {
  adapter: Adapter,
  backend: Backend,
  device: Device,
  queue: Queue,
  texture_layout: BindGroupLayout,
  sampler: Sampler,
}

impl Gpu {
  fn state(&self, surface: Option<&Surface<'_>>) -> Option<&State> {
    if let Some(state) = self.state.get() {
      return Some(state);
    }
    let compatible =
      |adapter: &Adapter| surface.is_none_or(|surface| adapter.is_surface_supported(surface));
    let directx = if cfg!(windows) {
      self
        .instance
        .enumerate_adapters(Backends::DX12)
        .into_iter()
        .filter(compatible)
        .min_by_key(|adapter| match adapter.get_info().device_type {
          DeviceType::DiscreteGpu => 0,
          DeviceType::IntegratedGpu => 1,
          DeviceType::VirtualGpu => 2,
          DeviceType::Other => 3,
          DeviceType::Cpu => 4,
        })
    } else {
      None
    };
    let preferred = directx.or_else(|| {
      pollster::block_on(self.instance.request_adapter(&RequestAdapterOptions {
        compatible_surface: surface,
        ..Default::default()
      }))
      .inspect_err(|error| eprintln!("wgpu adapter: {error}"))
      .ok()
    });
    let attempted = preferred.as_ref().map(|adapter| adapter.get_info());
    let initialize = |adapter: Adapter| {
      let info = adapter.get_info();
      if std::env::var_os("MOXY_GPU_DEBUG").is_some() {
        eprintln!("wgpu adapter: {info:?}");
      }
      let required_features = adapter.features() & Features::DUAL_SOURCE_BLENDING;
      let descriptor = DeviceDescriptor { required_features, ..Default::default() };
      let result = pollster::block_on(adapter.request_device(&descriptor)).or_else(|error| {
        if required_features.is_empty() { return Err(error); }
        pollster::block_on(adapter.request_device(&DeviceDescriptor::default()))
      });
      let (device, queue) = result
          .inspect_err(|error| eprintln!("wgpu {:?} device: {error}", info.backend))
          .ok()?;
      Some((adapter, info.backend, device, queue))
    };
    let (adapter, backend, device, queue) = preferred.and_then(initialize).or_else(|| {
      self
        .instance
        .enumerate_adapters(Backends::all())
        .into_iter()
        .filter(|adapter| {
          attempted
            .as_ref()
            .is_none_or(|info| &adapter.get_info() != info)
        })
        .filter(compatible)
        .find_map(initialize)
    })?;
    let texture_layout = device.create_bind_group_layout(&BindGroupLayoutDescriptor {
      label: Some("atlas layout"),
      entries: &[
        BindGroupLayoutEntry {
          binding: 0,
          visibility: ShaderStages::FRAGMENT,
          count: None,
          ty: BindingType::Texture {
            sample_type: TextureSampleType::Float { filterable: true },
            view_dimension: TextureViewDimension::D2,
            multisampled: false,
          },
        },
        BindGroupLayoutEntry {
          binding: 1,
          visibility: ShaderStages::FRAGMENT,
          count: None,
          ty: BindingType::Sampler(SamplerBindingType::Filtering),
        },
      ],
    });
    let sampler = device.create_sampler(&SamplerDescriptor {
      label: Some("atlas sampling"),
      mag_filter: FilterMode::Linear,
      min_filter: FilterMode::Linear,
      ..Default::default()
    });
    self
      .state
      .set(State {
        adapter,
        backend,
        device,
        queue,
        texture_layout,
        sampler,
      })
      .ok()?;
    self.state.get()
  }
}

#[unsafe(no_mangle)]
pub extern "C" fn mxg_new() -> *mut Gpu {
  let backends = if cfg!(windows) {
    Backends::DX12 | Backends::VULKAN
  } else {
    Backends::VULKAN
  };
  let backends = Backends::from_env()
    .map(|configured| configured & backends)
    .filter(|configured| !configured.is_empty())
    .unwrap_or(backends);
  Box::into_raw(Box::new(Gpu {
    instance: Instance::new(&InstanceDescriptor {
      backends,
      ..Default::default()
    }),
    state: OnceCell::new(),
    #[cfg(windows)]
    composition: OnceCell::new(),
  }))
}

#[unsafe(no_mangle)]
pub extern "C" fn mxg_backend(gpu: &Gpu) -> *const std::ffi::c_char {
  match gpu.state.get().map(|state| state.backend) {
    Some(Backend::Dx12) => c"wgpu · Direct3D 12".as_ptr(),
    Some(Backend::Vulkan) => c"wgpu · Vulkan".as_ptr(),
    _ => c"wgpu".as_ptr(),
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxg_free(gpu: *mut Gpu) {
  if !gpu.is_null() {
    drop(unsafe { Box::from_raw(gpu) });
  }
}

#[unsafe(no_mangle)]
pub extern "C" fn mxg_scene_new(gpu: &Gpu, target: &Target) -> *mut Scene {
  let Some(state) = gpu.state.get() else {
    return std::ptr::null_mut();
  };
  Scene::new(state, target.format())
    .map_or(std::ptr::null_mut(), |scene| Box::into_raw(Box::new(scene)))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxg_scene_free(scene: *mut Scene) {
  if !scene.is_null() {
    drop(unsafe { Box::from_raw(scene) });
  }
}
