use raw_window_handle::{RawDisplayHandle, RawWindowHandle};
#[cfg(windows)]
use raw_window_handle::{Win32WindowHandle, WindowsDisplayHandle};
#[cfg(target_os = "linux")]
use raw_window_handle::{
  WaylandDisplayHandle, WaylandWindowHandle, XlibDisplayHandle, XlibWindowHandle,
};
#[cfg(target_os = "linux")]
use std::ffi::{c_int, c_ulong};
use std::ffi::c_void;
#[cfg(target_os = "linux")]
use std::ptr::NonNull;
use std::{slice, sync::mpsc};
use wgpu::*;
#[cfg(windows)]
use windows_core::Interface;

use crate::{Gpu, State};
#[cfg(windows)]
use crate::composition::{self, Composition};

pub struct Target {
  image: Image,
  format: TextureFormat,
}

enum Image {
  Window(WindowSurface),
  Snapshot(Texture),
}

struct WindowSurface {
  surface: Surface<'static>,
  config: SurfaceConfiguration,
  configured: bool,
  transparent_alpha: Option<CompositeAlphaMode>,
  #[cfg(windows)]
  composition: Option<Composition>,
}

enum WindowAlpha {
  Opaque,
  Premultiplied,
  #[cfg(target_os = "linux")]
  X11,
}

pub struct Frame {
  pub view: TextureView,
  pub surface: Option<SurfaceTexture>,
}

impl Target {
  pub(crate) fn format(&self) -> TextureFormat {
    self.format
  }

  fn frame(&mut self, state: &State, width: u32, height: u32) -> Option<Frame> {
    let limit = state.device.limits().max_texture_dimension_2d;
    if width == 0 || height == 0 || width > limit || height > limit {
      return None;
    }
    match &mut self.image {
      Image::Snapshot(texture) => {
        Some(Frame { view: texture.create_view(&TextureViewDescriptor::default()), surface: None })
      }
      Image::Window(window) => {
        if (!window.configured || window.config.width != width || window.config.height != height)
          && !window.configure(state, width, height)
        {
          return None;
        }
        let surface_frame = match window.surface.get_current_texture() {
          Err(SurfaceError::Lost | SurfaceError::Outdated) => {
            if !window.configure(state, width, height) { return None; }
            window.surface.get_current_texture().ok()?
          }
          Ok(frame) => frame,
          Err(SurfaceError::Timeout) => return None,
          Err(error) => {
            eprintln!("wgpu surface: {error}");
            return None;
          }
        };
        let view = surface_frame
          .texture
          .create_view(&TextureViewDescriptor { format: Some(self.format), ..Default::default() });
        Some(Frame { view, surface: Some(surface_frame) })
      }
    }
  }
}

impl WindowSurface {
  fn into_target(self) -> *mut Target {
    let format = self.config.format.remove_srgb_suffix();
    Box::into_raw(Box::new(Target { image: Image::Window(self), format }))
  }

  fn configure(&mut self, state: &State, width: u32, height: u32) -> bool {
    self.configured = false;
    self.config.width = width;
    self.config.height = height;
    // native swap-chain creation can fail after the surface advertises support
    let filters = [ErrorFilter::OutOfMemory, ErrorFilter::Internal, ErrorFilter::Validation];
    for filter in filters {
      state.device.push_error_scope(filter);
    }
    self.surface.configure(&state.device, &self.config);
    let errors = filters.map(|_| pollster::block_on(state.device.pop_error_scope()));
    if let Some(error) = errors.into_iter().flatten().next() {
      eprintln!("wgpu surface configuration: {error}");
      return false;
    }
    #[cfg(windows)]
    if let Some(composition) = &self.composition {
      // configuring the first swap chain sets the visual's content inside wgpu
      if let Err(error) = composition.commit() {
        eprintln!("Windows composition commit: {error}");
        return false;
      }
    }
    self.configured = true;
    true
  }
}

#[unsafe(no_mangle)]
pub extern "C" fn mxg_acquire(
  gpu: &Gpu,
  target: &mut Target,
  width: u32,
  height: u32,
) -> *mut Frame {
  let none = std::ptr::null_mut();
  let Some(state) = gpu.state.get() else { return none };
  target.frame(state, width, height).map_or(none, |frame| Box::into_raw(Box::new(frame)))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxg_frame_free(frame: *mut Frame) {
  if !frame.is_null() {
    drop(unsafe { Box::from_raw(frame) });
  }
}

#[cfg(target_os = "linux")]
#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxg_surface(
  gpu: &Gpu,
  display: *mut c_void,
  wayland_surface: *mut c_void,
  x11_window: c_ulong,
  screen: c_int,
  alpha_visual: c_ulong,
) -> *mut Target {
  let none = std::ptr::null_mut();
  let Some(display) = NonNull::new(display) else { return none };
  let (raw_display_handle, raw_window_handle) = if let Some(window) = NonNull::new(wayland_surface)
  {
    (WaylandDisplayHandle::new(display).into(), WaylandWindowHandle::new(window).into())
  } else if x11_window != 0 {
    let mut handle = XlibWindowHandle::new(x11_window);
    handle.visual_id = alpha_visual;
    (XlibDisplayHandle::new(Some(display), screen).into(), handle.into())
  } else {
    return none;
  };

  let alpha = match raw_window_handle {
    RawWindowHandle::Wayland(_) => WindowAlpha::Premultiplied,
    RawWindowHandle::Xlib(handle) if handle.visual_id != 0 => WindowAlpha::X11,
    _ => WindowAlpha::Opaque,
  };
  unsafe { surface(gpu, raw_display_handle, raw_window_handle, alpha) }
}

#[cfg(windows)]
#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxg_hwnd(gpu: &Gpu, hwnd: *mut c_void, instance: *mut c_void) -> *mut Target {
  use std::num::NonZeroIsize;
  let Some(hwnd) = NonZeroIsize::new(hwnd as isize) else { return std::ptr::null_mut() };
  let mut window = Win32WindowHandle::new(hwnd);
  window.hinstance = NonZeroIsize::new(instance as isize);
  unsafe { surface(gpu, WindowsDisplayHandle::new().into(), window.into(), WindowAlpha::Opaque) }
}

#[cfg(windows)]
#[unsafe(no_mangle)]
pub extern "C" fn mxg_composition(
  gpu: &Gpu, hwnd: *mut c_void, width: u32, height: u32,
) -> *mut Target {
  let build = || {
    let device = composition::device(gpu)?;
    let (composition, visual) = Composition::new(device, hwnd)
      .inspect_err(|error| eprintln!("Windows composition target: {error}"))
      .ok()?;
    // wgpu retains the visual until its surface is dropped
    let surface = unsafe {
      gpu.instance.create_surface_unsafe(SurfaceTargetUnsafe::CompositionVisual(visual.as_raw()))
    }
    .inspect_err(|error| eprintln!("Windows composition surface: {error}"))
    .ok()?;
    let mut window = window_surface(gpu, surface, WindowAlpha::Premultiplied)?;
    window.config.alpha_mode = window.transparent_alpha?;
    window.composition = Some(composition);
    let state = gpu.state.get()?;
    let limit = state.device.limits().max_texture_dimension_2d;
    window
      .configure(state, width.clamp(1, limit), height.clamp(1, limit))
      .then(|| window.into_target())
  };
  build().unwrap_or(std::ptr::null_mut())
}

unsafe fn surface(
  gpu: &Gpu, raw_display_handle: RawDisplayHandle, raw_window_handle: RawWindowHandle,
  alpha: WindowAlpha,
) -> *mut Target {
  let none = std::ptr::null_mut();
  // the window adapter keeps the native display and window alive until this target is dropped.
  let Ok(surface) = (unsafe {
    gpu.instance.create_surface_unsafe(SurfaceTargetUnsafe::RawHandle {
      raw_display_handle,
      raw_window_handle,
    })
  })
  .inspect_err(|error| eprintln!("wgpu surface creation: {error}")) else {
    return none;
  };
  window_surface(gpu, surface, alpha).map_or(none, WindowSurface::into_target)
}

fn window_surface(gpu: &Gpu, surface: Surface<'static>, alpha: WindowAlpha) -> Option<WindowSurface> {
  let state = gpu.state(Some(&surface))?;
  let Some(mut config) = surface.get_default_config(&state.adapter, 1, 1) else {
    eprintln!("wgpu surface is incompatible with the selected adapter");
    return None;
  };
  let capabilities = surface.get_capabilities(&state.adapter);
  if let Some(linear) = capabilities.formats.into_iter().find(|format| !format.is_srgb()) {
    config.format = linear;
  }
  let format = config.format.remove_srgb_suffix();
  if config.format != format {
    config.view_formats.push(format);
  }
  config.present_mode = PresentMode::Fifo;
  config.desired_maximum_frame_latency = 2;
  let modes = &capabilities.alpha_modes;
  let premultiplied = modes.contains(&CompositeAlphaMode::PreMultiplied)
    .then_some(CompositeAlphaMode::PreMultiplied);
  let transparent_alpha = match alpha {
    WindowAlpha::Opaque => None,
    WindowAlpha::Premultiplied => premultiplied,
    #[cfg(target_os = "linux")]
    WindowAlpha::X11 => premultiplied.or_else(|| {
      modes.contains(&CompositeAlphaMode::Inherit).then_some(CompositeAlphaMode::Inherit)
    }),
  };
  Some(WindowSurface {
    surface, config, configured: false, transparent_alpha,
    #[cfg(windows)]
    composition: None,
  })
}

#[unsafe(no_mangle)]
pub extern "C" fn mxg_transparency_supported(target: &Target) -> bool {
  matches!(&target.image, Image::Window(window) if window.transparent_alpha.is_some())
}

#[unsafe(no_mangle)]
pub extern "C" fn mxg_set_transparency(target: &mut Target, transparent: bool) -> bool {
  let Image::Window(window) = &mut target.image else {
    return false;
  };
  #[cfg(windows)]
  if window.composition.is_some() {
    // DXGI keeps the alpha mode across ResizeBuffers; only the GPU clear changes.
    return true;
  }
  let alpha = if transparent {
    let Some(alpha) = window.transparent_alpha else { return false };
    alpha
  } else {
    CompositeAlphaMode::Auto
  };
  if window.config.alpha_mode != alpha {
    window.config.alpha_mode = alpha;
    window.configured = false;
  }
  true
}

#[unsafe(no_mangle)]
pub extern "C" fn mxg_offscreen(gpu: &Gpu, width: u32, height: u32) -> *mut Target {
  let none = std::ptr::null_mut();
  let Some(state) = gpu.state(None) else { return none };
  let limit = state.device.limits().max_texture_dimension_2d;
  if width == 0 || height == 0 || width > limit || height > limit {
    return none;
  }
  let format = TextureFormat::Rgba8Unorm;
  let texture = state.device.create_texture(&TextureDescriptor {
    label: Some("snapshot"),
    size: Extent3d { width, height, depth_or_array_layers: 1 },
    mip_level_count: 1,
    sample_count: 1,
    dimension: TextureDimension::D2,
    format,
    view_formats: &[],
    usage: TextureUsages::RENDER_ATTACHMENT | TextureUsages::COPY_SRC,
  });
  Box::into_raw(Box::new(Target { image: Image::Snapshot(texture), format }))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxg_target_free(target: *mut Target) {
  if !target.is_null() {
    drop(unsafe { Box::from_raw(target) });
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxg_readback(gpu: &Gpu, target: &Target, output: *mut u8) -> bool {
  let (Some(state), Image::Snapshot(texture)) = (gpu.state.get(), &target.image) else {
    return false;
  };
  let extent = texture.size();
  let stride = extent.width * 4;
  let padded = stride.next_multiple_of(COPY_BYTES_PER_ROW_ALIGNMENT);
  let device = &state.device;
  let readback = device.create_buffer(&BufferDescriptor {
    label: Some("snapshot readback"),
    size: u64::from(padded) * u64::from(extent.height),
    usage: BufferUsages::COPY_DST | BufferUsages::MAP_READ,
    mapped_at_creation: false,
  });
  let mut encoder =
    device.create_command_encoder(&CommandEncoderDescriptor { label: Some("snapshot") });
  encoder.copy_texture_to_buffer(
    texture.as_image_copy(),
    TexelCopyBufferInfo {
      buffer: &readback,
      layout: TexelCopyBufferLayout {
        offset: 0,
        bytes_per_row: Some(padded),
        rows_per_image: None,
      },
    },
    extent,
  );
  state.queue.submit([encoder.finish()]);
  let (sender, receiver) = mpsc::sync_channel(1);
  let bytes = readback.slice(..);
  bytes.map_async(MapMode::Read, move |result| {
    let _ = sender.send(result);
  });
  if device.poll(PollType::Wait).is_err() || !matches!(receiver.recv(), Ok(Ok(()))) {
    return false;
  }
  let source = bytes.get_mapped_range();
  let stride = stride as usize;
  let destination = unsafe { slice::from_raw_parts_mut(output, stride * extent.height as usize) };
  for (to, from) in destination.chunks_exact_mut(stride).zip(source.chunks_exact(padded as usize)) {
    to.copy_from_slice(&from[..stride]);
  }
  true
}
