mod geometry;
mod text;
mod tree;

use accesskit::{ActionHandler, ActionRequest, ActivationHandler, Rect, Role, TreeUpdate};
use accesskit_windows::Adapter;
use std::{
  cell::RefCell,
  ffi::{CStr, c_char, c_long, c_void},
  mem, ptr,
  rc::Rc,
  sync::{Arc, Mutex, PoisonError},
};
use tree::{Element, Snapshot};
use windows::Win32::{
  Foundation::{HWND, LPARAM, WPARAM},
  UI::{
    Accessibility::{IRawElementProviderSimple, UiaReturnRawElementProvider},
    WindowsAndMessaging::PostMessageW,
  },
};

struct Queue {
  hwnd: usize,
  message: u32,
  pending: Vec<ActionRequest>,
}

struct Requests(Arc<Mutex<Queue>>);

impl ActionHandler for Requests {
  fn do_action(&mut self, request: ActionRequest) {
    let mut queue = self.0.lock().unwrap_or_else(PoisonError::into_inner);
    if queue.hwnd == 0 {
      return;
    }
    if queue.pending.is_empty() {
      let hwnd = HWND(queue.hwnd as *mut c_void);
      if unsafe { PostMessageW(Some(hwnd), queue.message, WPARAM(0), LPARAM(0)) }.is_err() {
        return;
      }
    }
    queue.pending.push(request);
  }
}

struct State {
  adapter: Adapter,
  title: String,
  published: Option<Rc<Snapshot>>,
  building: Option<Snapshot>,
  next_id: u64,
  lines: Vec<geometry::Line>,
}

struct Initial(Option<Rc<Snapshot>>);

impl ActivationHandler for Initial {
  fn request_initial_tree(&mut self) -> Option<TreeUpdate> {
    self.0.as_ref().map(|tree| tree.update.clone())
  }
}

// only the HWND's thread touches the adapter and snapshots. COM threads post actions.
pub struct Access {
  queue: Arc<Mutex<Queue>>,
  state: RefCell<State>,
}

type Dispatch =
  unsafe extern "C" fn(*mut c_void, *const c_char, i32, *const c_char, c_long, c_long);

unsafe fn read<'a>(value: *const c_char) -> &'a str {
  if value.is_null() {
    return "";
  }
  unsafe { CStr::from_ptr(value) }
    .to_str()
    .unwrap_or_default()
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxa_new(
  hwnd: *mut c_void,
  message: u32,
  title: *const c_char,
  focused: i32,
) -> *mut Access {
  let queue = Arc::new(Mutex::new(Queue {
    hwnd: hwnd as usize,
    message,
    pending: Vec::new(),
  }));
  let adapter = Adapter::new(HWND(hwnd), focused != 0, Requests(Arc::clone(&queue)));
  Box::into_raw(Box::new(Access {
    queue,
    state: RefCell::new(State {
      adapter,
      title: unsafe { read(title) }.to_owned(),
      published: None,
      building: None,
      next_id: 1,
      lines: Vec::new(),
    }),
  }))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxa_free(access: *mut Access) {
  let access = unsafe { Box::from_raw(access) };
  let hwnd = {
    let mut queue = access.queue.lock().unwrap_or_else(PoisonError::into_inner);
    queue.pending.clear();
    HWND(mem::take(&mut queue.hwnd) as *mut c_void)
  };
  drop(access);
  unsafe {
    UiaReturnRawElementProvider(
      hwnd,
      WPARAM(0),
      LPARAM(0),
      None::<&IRawElementProviderSimple>,
    )
  };
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxa_getobject(access: &Access, key: usize, data: isize) -> isize {
  let result = {
    let State {
      adapter, published, ..
    } = &mut *access.state.borrow_mut();
    adapter.handle_wm_getobject(WPARAM(key), LPARAM(data), &mut Initial(published.clone()))
  };
  // returning a provider or raising events can synchronously send WM_GETOBJECT again.
  result.map_or(0, |result| result.into().0)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxa_focus(access: &Access, focused: i32) {
  let events = access
    .state
    .borrow_mut()
    .adapter
    .update_window_focus_state(focused != 0);
  if let Some(events) = events {
    events.raise();
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxa_begin(access: &Access) {
  let mut state = access.state.borrow_mut();
  state.lines.clear();
  state.building = Some(Snapshot::new(&state.title));
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxa_set_title(access: &Access, name: *const c_char) {
  let name = unsafe { read(name) };
  let events = {
    let State {
      adapter, title, building, published, ..
    } = &mut *access.state.borrow_mut();
    if title == name {
      return;
    }
    name.clone_into(title);
    if let Some(tree) = building {
      tree.set_title(name);
    }
    let Some(tree) = published else { return };
    let tree = Rc::make_mut(tree);
    tree.set_title(name);
    adapter.update_if_active(|| tree.root_update())
  };
  if let Some(events) = events {
    events.raise();
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxa_text_line(
  access: &Access,
  start: c_long,
  end: c_long,
  next: c_long,
  x: f32,
  y: f32,
  height: f32,
  cx: f32,
  cy: f32,
  cw: f32,
  ch: f32,
  scale: f32,
  upstream: i32,
  text: *const c_char,
  shape: *mut c_void,
) {
  if start < 0
    || end < start
    || next < end
    || scale <= 0.0
    || [x, y, height, cx, cy, cw, ch, scale]
      .into_iter()
      .any(|v| !v.is_finite())
  {
    return;
  }
  let clip = Rect::new(
    cx.into(),
    cy.into(),
    f64::from(cx) + f64::from(cw.max(0.0)),
    f64::from(cy) + f64::from(ch.max(0.0)),
  );
  let measured = !text.is_null() && cw > 0.0 && ch > 0.0 && y < cy + ch && y + height > cy;
  let geometry = if measured && !shape.is_null() {
    unsafe { moxywgpu::rich_text_geometry(shape) }
  } else if measured {
    moxywgpu::text_geometry(unsafe { read(text) }, 14.0, 0)
  } else {
    moxywgpu::TextGeometry::default()
  };
  access.state.borrow_mut().lines.push(geometry::Line {
    start: start as usize,
    end: end as usize,
    next: next as usize,
    x: x.into(),
    y: y.into(),
    height: height.max(0.0).into(),
    scale: scale.into(),
    upstream: upstream != 0,
    clip,
    geometry,
  });
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxa_add(
  access: &Access,
  id: *const c_char,
  parent: *const c_char,
  role: i32,
  label: *const c_char,
  value: *const c_char,
  x: f32,
  y: f32,
  w: f32,
  h: f32,
  focused: i32,
  focusable: i32,
  disabled: i32,
  anchor: c_long,
  caret: c_long,
) {
  let mut state = access.state.borrow_mut();
  let lines = mem::take(&mut state.lines);
  let role = match role {
    1 => Role::Label,
    2 => Role::Button,
    3 => Role::CheckBox,
    4 => Role::Slider,
    5 => Role::TextInput,
    6 => Role::Image,
    7 => Role::MultilineTextInput,
    8 => Role::Dialog,
    _ => return,
  };
  let key = unsafe { read(id) };
  if key.is_empty() {
    return;
  }
  let State {
    published,
    building,
    next_id,
    ..
  } = &mut *state;
  if let Some(tree) = building {
    tree.add(
      published.as_deref(),
      next_id,
      Element {
        key,
        parent: unsafe { read(parent) },
        role,
        label: unsafe { read(label) },
        value: unsafe { read(value) },
        bounds: Rect::new(x as f64, y as f64, (x + w) as f64, (y + h) as f64),
        focused: focused != 0,
        focusable: focusable != 0,
        disabled: disabled != 0,
        anchor,
        caret,
      },
      &lines,
    );
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxa_end(access: &Access) {
  let events = {
    let State {
      adapter,
      published,
      building,
      ..
    } = &mut *access.state.borrow_mut();
    let Some(tree) = building.take() else { return };
    let events = adapter.update_if_active(|| {
      published
        .as_ref()
        .map_or_else(|| tree.update.clone(), |old| tree.changes(old))
    });
    *published = Some(Rc::new(tree));
    events
  };
  if let Some(events) = events {
    events.raise();
  }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn mxa_dispatch(access: &Access, data: *mut c_void, dispatch: Dispatch) {
  let pending = mem::take(
    &mut access
      .queue
      .lock()
      .unwrap_or_else(PoisonError::into_inner)
      .pending,
  );
  for request in pending {
    let command = access
      .state
      .borrow()
      .published
      .as_ref()
      .and_then(|tree| tree.command(request));
    if let Some(command) = command {
      let value = command
        .value
        .as_ref()
        .map_or(ptr::null(), |value| value.as_ptr());
      unsafe {
        dispatch(
          data,
          command.key.as_ptr(),
          command.kind,
          value,
          command.start,
          command.end,
        )
      };
    }
  }
}
