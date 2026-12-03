use std::ffi::c_void;
use windows::Win32::Foundation::HWND;
use windows::Win32::Graphics::DirectComposition::{
  DCompositionCreateDevice2, IDCompositionDesktopDevice, IDCompositionTarget, IDCompositionVisual,
};
use windows_core::{IUnknown, Interface};

use crate::Gpu;

pub(crate) type Device = IDCompositionDesktopDevice;

pub(crate) struct Composition {
  device: Device,
  target: IDCompositionTarget,
}

impl Composition {
  pub(crate) fn new(
    device: &Device, hwnd: *mut c_void,
  ) -> windows_core::Result<(Self, IDCompositionVisual)> {
    unsafe {
      let target = device.CreateTargetForHwnd(HWND(hwnd), true)?;
      let visual: IDCompositionVisual = device.CreateVisual()?.cast()?;
      target.SetRoot(&visual)?;
      Ok((Self { device: device.clone(), target }, visual))
    }
  }

  pub(crate) fn commit(&self) -> windows_core::Result<()> {
    unsafe { self.device.Commit() }
  }
}

impl Drop for Composition {
  fn drop(&mut self) {
    unsafe {
      if self.target.SetRoot(None::<&IDCompositionVisual>).is_ok() {
        let _ = self.commit();
      }
    }
  }
}

pub(crate) fn device(gpu: &Gpu) -> Option<&Device> {
  if gpu.state.get().is_some_and(|state| state.backend != wgpu::Backend::Dx12) {
    return None;
  }
  gpu.composition
    .get_or_init(|| {
      // wgpu supplies the swap chain, so DirectComposition need not allocate a surface.
      let device = unsafe { DCompositionCreateDevice2(None::<&IUnknown>) }.ok()?;
      (!gpu.instance.enumerate_adapters(wgpu::Backends::DX12).is_empty()).then_some(device)
    })
    .as_ref()
}

#[unsafe(no_mangle)]
pub extern "C" fn mxg_composition_available(gpu: &Gpu) -> bool {
  device(gpu).is_some()
}
