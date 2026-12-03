# Moxy UI

Moxy UI ports GPUI's retained state and immediate element API to Moxy. Views build
trees of elements, the layout pass resolves bounds in logical points, and the
GPU draws the scene. Moxy owns flex, block, and grid layout, as well as controls,
focus, scrolling, text editing, and application state. The shared Moxy scene code
handles layer ordering, draw batches, quads, path tiling, image and SVG
placement, text decorations, and the glyph atlas.

The Objective-C macOS backend calls AppKit for windows and system input, Core
Text for shaping and glyph rasterization, ImageIO for still images, and Metal
for compositing. A layer-backed `NSView` presents directly through `CAMetalLayer`.
AppKit supplies the window frame, system menus, and file
dialogs. Cocoa accessibility elements expose the Moxy tree to system assistive
technology. Moxy UI and Kitchen Sink build without SDL.

On Linux, Moxy connects directly to Wayland or X11 and renders through wgpu
over Vulkan. Both backends handle keyboard layouts, composition, clipboard,
and incoming text and file drops. The Wayland backend uses xdg-shell,
fractional scaling, and text-input-v3 when the compositor supports them.
When the compositor leaves window decorations to the app, Moxy provides a
title bar with accessible window buttons, title dragging, and edge resizing.
The requested window size and minimum size describe the app content.

On Linux, cosmic-text shapes text and Swash rasterizes glyphs. GdkPixbuf decodes
still images. The renderer composites glyphs, textures, paths, and quads with
a WGSL pipeline, instanced draws, and storage buffers.
The same Moxy semantics are exported over the Linux AT-SPI bus.
On Windows, Win32 supplies windows, per-monitor DPI, input, and clipboard.
IMM32 supplies input-method composition. Moxy draws marked text in its editors
and positions the system candidate window at the caret. OLE copies Unicode text
and files between applications. AccessKit connects the Moxy
tree to Windows UI Automation, including control actions and editor text selections.
DirectWrite supplies font matching,
shaping, wrapping, and glyph masks. The wgpu renderer composites the glyph atlas
and scene over Direct3D 12 or Vulkan. The desktop backends share a Rust library
for SVG rasterization and animated-image decoding. Moxy manages the desktop
decoded-image and SVG raster cache, including background loads and resize
fallbacks. Moxy also manages user background jobs on desktop and in the
threaded browser build.

The current builds use Rust for SVG and animated images, Linux and web text,
and the desktop wgpu driver. Platform adapters provide the window, input, font,
and GPU APIs.

## Build

Use the compiler built from the sibling `moxy` checkout and Rust 1.85 or later
with Cargo. The Makefile builds the Rust library from its locked dependencies.

```sh
make -C ui
make -C ui test
```

On macOS the Makefile uses `moxy.yaml` to build the Objective-C platform sources.
Run `make -C ui testmacwindow` in a desktop session to check drawable sizing,
live resize, display-link frames, and hide and restore. `make -C ui testmacsurface`
checks offscreen Metal rendering without opening a window.
On Linux, install the X11, Xcursor, XRandR, and xkbcommon headers, GdkPixbuf, GLib,
the AT-SPI headers, `pkg-config`, system fonts, and a Vulkan driver.
On Debian 13 these are available through apt.

```sh
sudo apt install build-essential pkg-config cargo rustc \
  libx11-dev libxrender-dev libxcursor-dev libxrandr-dev libxkbcommon-dev fonts-noto-core fonts-noto-color-emoji \
  libgdk-pixbuf-2.0-dev libglib2.0-dev libatspi2.0-dev \
  at-spi2-core mesa-vulkan-drivers
```

Install Wayland 1.22 or later and the protocol definitions (`libwayland-dev`
and `wayland-protocols`) with `wayland-scanner` on PATH. Build the library and app with
`MOXY_WAYLAND=0` for X11 only. The default build uses Wayland when its
environment is available and otherwise uses X11. Set `MOXY_WINDOW_SYSTEM` to
`x11` or `wayland` to select a backend explicitly.

Windows builds use a MinGW toolchain and a matching Rust target. The DirectWrite
font loader requires Windows 10 version 1703 or later. On x64, use
`x86_64-pc-windows-gnu` with `x86_64-w64-mingw32-gcc`. On ARM64, use
`aarch64-pc-windows-gnullvm` with LLVM MinGW and set
`CARGO_TARGET_AARCH64_PC_WINDOWS_GNULLVM_LINKER=aarch64-w64-mingw32-clang`.
Pass `MOXY_WINDOWS_TARGET` to Make on native or cross-build hosts. Use
`WINDOWS_TOOL_PREFIX` to point at a toolchain outside PATH, and
`WINDOWS_RUN` to run the Windows executables with a compatibility runner.

Use the [Kitchen Sink manifest](../kitchensink/moxy.yaml) for a macOS project
dependency and its [Makefile](../kitchensink/Makefile) for Linux and Windows.
Native callers link the matching `libmoxysvg.a` and `libmoxyscene.a` after the UI archive.

```mxy
#include "ui.mxy"
using ui;

int main() {
  return ui::run((App app) => {
    open_window(app, WindowOptions{ .title = "Hello", .width = 440, .height = 240 },
      (Window window) => {
        Element root = div();
        root.style.padding = inset(24, 24);
        root.style.paint.fill = rgb(0x202844);
        child(root, label("Hello from Moxy", 28, Font::Display, rgb(0xffffff)));
        return root;
      });
  });
}
```

## Framework

- **Windows and state** use `run`, `open_window`, retained Moxy `ref struct`
  state, and explicit `invalidate` calls. `signal`, `observe`, and `watch`
  propagate state changes across windows. `after` schedules work on the UI loop.
  `on_next_frame(window, callback)` requests one frame and runs the callback
  with the window and monotonic frame time in seconds before layout and painting.
  Call `invalidate` if the callback changes the view. Callbacks added while a
  frame is running wait for the following frame, and closing the window cancels
  its pending callbacks.
- **Background tasks** use `spawn_background(app, compute)` or
  `spawn_background_for(window, compute)`. The compute closure runs on a worker
  and returns a completion closure that receives the live app or window on the
  UI thread. Capture immutable or synchronized inputs and update UI state in the
  completion closure. Call the task APIs on the UI thread. Submission returns
  null if the queue cannot accept work.
  `background_status(task)` reports pending, completed, or cancelled.
  `cancel_background(task)` drops queued work and suppresses completion for work
  already running. Closing a window cancels its tasks, and quitting cancels all
  outstanding tasks. The app keeps submitted work alive if the caller drops its
  handle. A running computation can finish after cancellation.
- **Entities** give a Moxy model an app-scoped identity and weak handles.
  Call entity APIs on the UI thread.
  Call `read_entity` from a model accessor to track reads during view building
  and painting. `update_entity` and `batch_entities` defer effects until the
  outer update finishes. `notify_entity` coalesces pending notifications and
  invalidates windows that still read the model. Keep an `observe_entity` or
  `subscribe_entity` token alive while receiving updates. A window can own a
  token with `keep_entity_subscription`. Typed model adapters expose their own
  event records through `entity_topic` and `emit_entity`. See the [counter model](../kitchensink/src/counter.mxy).
  `on_entity_release(entity, callback)` runs once after the last strong handle
  is gone, at the next app update flush. The callback receives the app and the
  released entity's ID. Keep its subscription in an owner that outlives the
  entity. Use a weak handle or capture a separate resource to clean up.
- **Elements and layout** use `div`, `row`, `stack`, or `grid`, with flex basis,
  wrapping and line alignment, grid column spans, point or percent dimensions,
  padding, clipping, and scrolling. Relative edges
  offset an element in its slot. Absolute edges anchor an element to its parent
  without taking up a flex slot or grid cell.
  An element with a stable ID and `Overflow::Scroll` displays a scrollbar when
  its content overflows. Drag the thumb or click the track to move through the
  content. By default, scrolling follows the region's layout axis and
  direction. Use `scroll_overflow(element, ScrollAxes::Horizontal)`,
  `ScrollAxes::Vertical`, or `ScrollAxes::Both` to choose the axes explicitly.
  A two-axis viewport handles both components of a diagonal gesture and shows
  an independent scrollbar for each overflowing axis.
- **Scroll handles** bind a persistent `scroll_handle()` to an ordinary
  container with a stable ID through `track_scroll(window, element, handle)`.
  Keep one handle per region.
  Query the viewport with `scroll_bounds` and the last layout's content
  translation and range with `scroll_offset` and `scroll_max_offset`.
  For a downward scroll, the content translation is negative. Child bounds
  use window coordinates before applying that translation. Use
  `scroll_item_bounds` and `scroll_child_count` to inspect in-flow children.
  `scroll_set_offset`, `scroll_to_item_start`, and `scroll_to_end` align the
  viewport in the next layout. `scroll_to_item` moves only as far as needed on
  each axis to reveal a child. An index request waits until that child is laid out.
- **Anchored elements** position a popup outside normal layout. Use
  `anchored_to(element, trigger, options)` to attach its corner to a trigger or
  `anchored(element, options)` for a point in window or parent coordinates.
  Attachments flip sides when that gives them more room. Point anchors can
  switch corners or snap to the viewport margins. The attachment follows later
  layout and scrolling, and hides when its trigger leaves the visible area.
  `deferred(element, priority)` draws and hit-tests a subtree above the main
  tree. Higher priorities draw last, and equal priorities follow tree order.
  `deferred_with_clip` keeps the parent's clip. Both preserve logical ancestry
  for input and actions.
- **Virtual lists** use `virtual_list` for fixed-height rows or
  `measured_list(window, id, state, viewport, render_row)` for a vertical list
  with variable heights. Keep a `list_state(count, estimated_height)` per list.
  The list measures visible rows and nearby rows at the current viewport width.
  `list_position` reports the top row's zero-based index and offset in points.
  Use `list_scroll_to` to jump to a row, or pass the count to scroll to the end.
  Call `list_splice` when rows are inserted or removed so the top visible item
  stays in place when it survives the edit.
  `list_set_follow_mode(window, state, ListFollowMode::Tail)` jumps to the end
  and keeps it visible as rows arrive or grow. Scrolling away pauses following.
  Returning to the end resumes it. Query the active state with
  `list_is_following_tail`, pause with `list_pause_following_tail`, or select
  `ListFollowMode::Normal` to disable automatic following.
  A measured list keeps the focused row mounted outside the viewport. Its
  focused control still accepts keyboard input and remains exposed to assistive
  technology. Give controls stable IDs across edits and update the list with
  `list_splice` so focus follows a surviving row.
- **Flex layout** uses Moxy for basis, grow and shrink, wrapping, and alignment.
  Set `style.reverse` for row or column reverse, `style.align_self` for item
  alignment, and `row_gap` or `column_gap` for separate spacing.
  `Align::Baseline` aligns text labels and styled text runs. Start and End
  follow the flex flow. PhysicalStart and PhysicalEnd follow the viewport axes.
  Flex and grid items support point, percentage, and automatic margins through
  `style.margin` and a preferred `style.aspect_ratio`.
  Text baselines propagate through nested containers and use the resolved first
  line of wrapping text.
- **Block flow** uses Moxy through `block()`. Children stack vertically and adjoining
  vertical margins can collapse across nested blocks. Padding separates the
  margins at that edge. Automatic horizontal margins can center a fixed-width
  child. Blocks support relative and absolute positioning, clipping, and
  independent scroll offsets.
- **Grids** use Moxy for track sizing, auto-placement, baseline alignment,
  and child bounds. Spanning items contribute their intrinsic sizes across
  the tracks they occupy, including tracks with fractional maximums.
  Use `grid(n)` for equal columns or `grid_tracks(columns, rows)` for explicit
  tracks. Tracks accept points, percentages, intrinsic sizes, fractions, and
  `minmax` or `fit_content` limits. Set implicit track sizes, separate gaps,
  row or column auto-flow, dense placement, and auto-fit or auto-fill on
  `style.grid`. Use `grid_place(item, rows, columns)` for placements and spans. Grid lines start at
  1, negative numbers count from the end, and 0 leaves placement automatic.
  For a scrollable grid with wrapping labels, use `track(max_content())` for
  implicit rows. Set a minimum height on the controls to keep short rows large
  enough for input. The tracks then grow with the wrapped content.
  An absolute child with a grid line uses that grid area for its insets.
- **Controls** provide buttons, toggles, sliders, and text editing. Give each
  interactive element a stable, unique ID within its window. `bind` connects a
  physical key and modifiers to an action.
  `tab_index` orders stops by ascending index and keeps tree order for ties.
  `tab_group` gives its children a local index order. `tab_stop(element, false)`
  skips the element during traversal while allowing programmatic focus.
  Use `focus_next` and `focus_prev` to move as Tab and Shift-Tab do. A `focus`
  request for a new ID waits until its element mounts or another request replaces it.
- **Pointer routing** uses `on_pointer(element, kind, phase, handler)` for move,
  down, up, and wheel events. Capture visits logical ancestors from the root
  toward the target. Bubble starts at the target and visits its ancestors in
  reverse order. A deferred popup retains its logical route. Give a control a
  stable ID to receive held primary-button moves and releases outside its bounds.
  The handler receives a `PointerEvent` with the target and current IDs,
  current bounds, and the original input. IDs are null for unnamed elements.
  A button press and release carry `event.input.click_count` to distinguish
  single and repeated clicks. AppKit supplies the count on macOS. Other
  backends without a native count group presses on the same button within
  four logical points and half a second.
  Set `element.cursor` to select an arrow, text, grab, resize, or drag-feedback
  cursor. Elements inherit the closest declared cursor by default. An explicit
  `Cursor::Arrow` overrides the inherited shape. Cursor changes also apply when
  the view rebuilds under a stationary pointer. The platform may reuse cursor
  artwork for related shapes.
  Typing and handled keyboard actions hide the pointer until it moves.
  Use `set_cursor_hide_mode(app, mode)` to limit automatic hiding to typing or
  disable it. `hide_cursor_until_mouse_moves(window)` also works explicitly.
  Return `PointerResponse` with
  `stop` to end listener delivery. Set `prevent_default` independently to
  cancel built-in focus, press, click, drag, editing, or scroll behavior for
  that event. Later listeners can read `event.input.default_prevented`. Legacy `on_event`
  callbacks follow the phase listeners and receive the same prevention flag.
  Use `invalidate(window)` when a listener changes state and needs a repaint.
- **Key release** arrives as `EventKind::KeyRelease` on `Element.on_event`.
  It carries the key code and current modifiers. It bubbles from the focused
  control through its parents until a listener returns `true`. Key bindings,
  text input, and repeat remain driven by key presses and text events.
- **Modifier changes** arrive as `EventKind::ModifiersChanged` on the same
  focus path, including when only a modifier key changes. Read `event.modifiers`,
  `event.caps_lock`, and `event.function`, or query `window_modifiers(window)`.
  A window clears held modifiers on blur. The Caps Lock indicator reflects
  the last platform report. Fn is available on hosts that report it.
- **Keyboard layout** uses `keyboard_layout(app)` to read the current layout
  identifier and display name, and `keyboard_layout_changes(app)` to observe
  changes on the UI thread. X11 and Wayland use the active XKB group name as
  both values. A desktop without layout information and the browser return an
  empty layout. Use `test_set_keyboard_layout` to simulate a switch in a
  headless app.
- **Tooltips** use `tooltip(element, build)` or `hoverable_tooltip(element, build)`
  on an element with a stable ID. The builder receives the window and returns a
  Moxy element. The tooltip opens after a half-second hover and lays out above
  the scene, fitting its position to the viewport. Use `tooltip_show_delay` after
  attaching the builder to set a delay in seconds. Hoverable tooltips accept
  pointer interaction and give the pointer half a second to cross from the
  trigger into the tooltip. Escape, loss of window focus, and a hidden or unmounted
  trigger dismiss the tooltip. Tooltips currently open from pointer hover.
- **Text editing** uses a persistent `TextInput` with `text_field` or
  `text_area`. Both handle keyboard and pointer selection, clipboard,
  composition, and undo and redo. The multiline area wraps at its assigned
  width and scrolls internally. Up and Down keep the caret's horizontal
  position across visual lines, and Home and End move within the current line.
  Double-click selects a word and triple-click selects a hard line. Dragging
  after either gesture extends the selection in the same units.
  The macOS input method can locate marked text and graphemes by screen point
  and query the first visual line of a range, including across soft wraps.
  It can replace a document range or revise part of an active composition.
  Accepting the composition records one undo step in Moxy.
  Wrapped labels and editors preserve each paragraph's base writing direction
  across soft wraps. A hard break starts a new paragraph.
  Use Option on macOS or Ctrl on Linux with the arrow and delete keys to edit by word.
  `undo_text` and `redo_text` also expose the edit history to callers.
  Create a formatted multiline document with `rich_text_input` and `formatted_span`.
  Use `set_text_format` with UTF-8 byte offsets to set font, size, ink, background, and
  emphasis. Use `toggle_text_effect` to apply bold, italic, underline, or strikethrough
  to a selection or to the next text entered at the caret. The shortcuts are B, I, U,
  and Shift-S with Command on macOS or Ctrl on Linux. Clipboard and accessibility
  text exchange use plain text.
- **Actions and keymaps** route a named `Action` and its tagged values through
  `on_action` listeners. Capture runs from the root toward focus and bubble
  runs back up. A handler returns `true` to consume the action. Use
  `dispatch_action` for the focused path or `dispatch_action_to` for a specific
  element. `bind_app_action` and `bind_action` accept sequences of `keystroke`
  or `logical_keystroke` values and context expressions such as
  `Workspace > (Editor && mode == write)`. Logical keys follow the active keyboard layout.
  Deeper contexts win, with window and newer bindings taking precedence on a tie.
  Prefixes wait up to one second and replay unmatched text at the original focus.
  Use `register_action` to publish typed defaults or `register_action_builder`
  to provide a validator and constructor. `build_action` resolves a name and
  arguments in the app's registry. `load_keymap` and `load_keymap_file` replace
  the app's configured bindings after the whole JSONC document validates.
  Each section has an optional `context` and a `bindings` object. Bind an action
  by name or with `[name, arguments]`. A `null` entry disables the same logical sequence.
  A section's `unbind` object disables one named action per sequence. Use
  `secondary-` for Command on macOS and Ctrl on Linux and Windows. A successful
  reload replays buffered text and clears unfinished chords.
  Set `"use_key_equivalents": true` on a section to localize its bindings and
  unbinds, or use `equivalent_keystroke(name, modifiers)` in a programmatic
  binding. macOS uses the GPUI layout mappings and Windows translates U.S.
  number and punctuation shortcuts through the active keyboard. Linux and
  the browser keep the authored shortcut. `key_equivalent(app, stroke)` yields
  the input stroke and the display label. When a layout changes a resolved
  shortcut, pending chords release their buffered text.
  `test_set_key_equivalents` supplies a mapping to a headless app.
- **Application menus** share `Menu` and `MenuItem` definitions for commands,
  separators, and submenus. `set_menus` installs the definitions on the app.
  On macOS, AppKit shows the menu bar and asks the key window whether an action
  is available. On Windows and Linux, apps can render the same definitions with
  `menu_panel` and pass a saved focus ID to preserve scoped action dispatch.
  `app_menus` returns the current definitions, and `native_app_menus` reports
  whether a system menu bar is available.
- **Dock menus** use `set_dock_menu` with the same `MenuItem` values. AppKit
  validates and dispatches the menu on macOS. Windows publishes Jump List tasks
  in command order, flattening submenus. Call `set_taskbar_app_id` before publishing
  the menu or opening windows. Read `dock_task_argument(args)` at startup and pass
  the positive command number to `perform_dock_menu_action` on the new window.
  On Linux, `app_dock_menu` exposes the model for in-app use.
- **Desktop links and files** use `open_url` for absolute URLs,
  `open_with_system` for local paths, and `reveal_path` to select a file in the
  system file manager. Relative paths resolve against the working directory and
  the packaged app's asset location. Linux uses the desktop's default
  application and FileManager1 interface, with a parent-folder fallback for
  file managers that lack selection support. Call these from the running app's
  UI thread with an existing local path or an absolute URL. They report whether
  the backend accepted the request. On Linux, the handoff completes asynchronously.
- **Window inventory** uses `app_windows(app)` to get the open windows in creation
  order, including hidden or minimized windows. `window_stack(app)` returns a
  front-to-back snapshot of presented windows, including ones covered by other
  windows. Hidden and minimized windows are absent from this snapshot. Stacking
  is available on macOS, Windows, X11, in the browser's single canvas, and in
  headless apps. Wayland and X11 window managers without a stacking hint report
  an error. Use `active_window(app)` to identify the focused window independently
  of the stack.
- **Power mode** uses `power_mode(app)` and `power_mode_changes(app)`. The signal
  emits on the UI thread after a change. Linux follows `ActiveProfile` from
  UPower PowerProfiles, with the older PowerProfiles service as a fallback.
  It reports `PowerUnknown` while connecting or after losing the power bus.
  macOS reports `PowerLow` when enabled and `PowerUnknown` otherwise. Win32 maps
  battery saver on to `PowerLow` and battery saver off to `PowerHigh`, as GPUI
  does. Browser apps report `PowerUnknown`. Use `test_set_power_mode` and pump the
  headless test loop to drive the same signal.
- **Sleep and wake** use `system_sleep_events(app)` and `system_wake_events(app)`
  for ordered notifications on the UI thread. Keep callbacks short. macOS uses
  workspace notifications, Windows uses suspend and automatic resume events,
  and Linux uses logind. The sleep hook observes the transition without holding
  a sleep inhibitor. Use `system_sleep_status(app)` and
  `system_sleep_status_changes(app)` to show whether the source is available
  and its latest event. Browsers report `SleepEventsUnavailable`.
  `test_system_sleep(app, sleeping)` exercises both hooks in a headless app.
- **Idle sleep requests** use `prevent_idle_sleep(app, reason, complete)` to
  request a desktop sleep inhibitor for the lifetime of an `IdleSleepGuard`.
  Call `release_idle_sleep(guard)` on the UI thread or drop the last reference.
  App shutdown releases any remaining guards. While the request is
  pending, `cancel_idle_sleep(request)` cancels it and clears its callback.
  Completion runs on the UI thread with a guard or an error. Linux requires the
  desktop portal, browser apps report unavailability, and headless tests
  simulate acquisition.
- **Displays** use `displays(app)`, `primary_display(app)`, `window_display(window)`,
  and `active_display(app)` for the display list, the primary display, a specific
  window's display, and the focused window's display. Entries
  contain a session-local ID, a name, logical bounds and work area, and display
  scale. An ID of zero means the requested display is unavailable.
  `display_changes(app)` signals topology or work-area changes so views can
  refresh with `watch`. Wayland reports the outputs intersecting a window via
  compositor events, uses the first intersecting output for the lookup, and
  leaves the primary display unset. Its work areas equal the full output bounds.
  `Display.refresh_hz` is the reported display rate on macOS, Windows, and
  Wayland. `window_refresh_interval(window)` returns seconds per refresh.
  Both report zero when the backend has no rate, including X11 and the browser.
  `window_display_changes(window)` signals when the current display or its
  reported properties change. Linux and Windows pace scheduled GPU frames
  independently for each window, using 60 Hz when the rate is unavailable.
  On Wayland, the compositor's frame callback also gates the next presentation.
- **Window appearance** uses `window_appearance(window)` or `app_appearance(app)`
  to read the effective appearance. On macOS it can also report vibrant light
  or vibrant dark. `dark_appearance` recognizes both dark variants. Moxy follows
  AppKit on macOS, Windows app color settings, the Linux Settings portal, and the
  browser's `prefers-color-scheme`. The default is light when the backend has no
  preference. Use `appearance_changes(app)` or `window_appearance_changes(window)`
  with `observe` or `watch`. Effective changes invalidate affected windows and
  deliver one notification after the current update. `set_appearance` selects
  `FollowSystem`, `PreferLight`, or `PreferDark` for the app. The override also
  applies to Moxy's client-side title bar and to native chrome on macOS.
  Use `test_set_system_appearance` in a headless app to simulate changes.
- **Window backgrounds** use `WindowOptions.background` and `set_window_background`
  to choose `OpaqueBackground`, `TransparentBackground`, or `BlurredBackground`.
  The GPU clears to alpha one for opaque windows and zero for the other modes.
  Transparent pixels reveal the desktop or the page behind the WebGPU canvas.
  Use `supports_transparent_windows(app)` before
  opening a transparent window, `supports_blurred_windows(app)` before opening a
  blurred window, and `supports_window_background` before changing an existing
  one. AppKit supplies the macOS blur material and honors Reduce Transparency.
  Wayland requires a premultiplied presentation mode and a compositor advertising
  blur through `ext-background-effect-v1`. Installing `plasma-wayland-protocols`
  before building also enables blur on older Plasma compositors. X11
  requires a compositor and must open the window with a transparent background
  to select an alpha visual. Windows uses a premultiplied DirectComposition
  swap chain with Direct3D 12 and uses Desktop Acrylic for blur on Windows 11
  build 22621 or later. If composition setup fails or Vulkan is selected,
  Windows uses the standard opaque HWND surface.
  Browser blur requires CSS `backdrop-filter` and switches to a solid backdrop
  when the browser reports `prefers-reduced-transparency: reduce`.
- **Window placement** uses `WindowOptions.placement` to choose a display.
  Specifying only its ID centers the frame in that display's work area.
  Set `has_origin` and `origin` for a logical-point offset from the top left
  of the work area. The offset is clamped to the available space. An unavailable
  display falls back to the primary display. X11 passes the initial position
  as a window-manager hint.
  Existing width and height options set the content size. `window_geometry`
  reports the current outer frame and content size. Wayland lets the compositor
  place regular windows. `supports_window_placement()` is false there and
  `window_geometry` reports sizes with `has_origin` unset.
- **Window modes** use `WindowOptions.mode` and `set_window_mode` for windowed,
  maximized, and fullscreen windows. The initial width and height specify the
  regular content size to restore to. A successful request can complete
  asynchronously. Read `window_mode` for the confirmed state and use
  `supports_window_mode` to check a live window's available transitions.
  macOS uses AppKit zoom and fullscreen Spaces. X11 requires a window manager
  with the corresponding EWMH support. Wayland uses its compositor's
  maximization policy and passes `placement.display_id` as the preferred
  output for initial fullscreen.
- **Window resizing** uses `resize_window(window, content)` with a `Size` in
  logical points. It applies the window's minimum content size and leaves
  keyboard focus alone. A `true` result means the platform accepted the request.
  Use `window_bounds_changes` to read the resulting size. Maximized, fullscreen,
  and compositor-tiled windows must be restored first. In the browser the page
  sizes the canvas and the request returns `false`.
  Set `WindowOptions.fixed_size` to disable interactive resizing of the normal
  desktop window. `resize_window` can still change the fixed content size.
  Use `window_has_fixed_size(window)` to read the option. X11 and Wayland
  express the size through window-manager or compositor constraints. The host
  page continues to control browser canvas size.
- **Window titles** use `set_window_title(window, title)` to update the native
  title, accessibility name, and Moxy-drawn title bar. A prepared window can be
  renamed before it is shown. The browser updates the page title. Use
  `window_title` to read the current value and `window_title_changes` to observe
  changes after the title is updated. Titles may be empty and must be valid
  UTF-8 without embedded NUL bytes.
- **Client title bars** use `WindowOptions.client_titlebar` to have Moxy draw
  the title, drag area, and window buttons. The platform still moves and resizes
  the window. Requested sizes describe the content below the title bar. Use
  `supports_client_titlebar(app)` before opening and
  `window_has_client_titlebar(window)` to read the active decoration. Wayland
  compositors can override the request. X11 requires a window manager with
  `_NET_WM_MOVERESIZE` support. The browser uses the page's canvas layout.
- **Window color space** uses `WindowOptions.color_space`. Window paint colors
  are encoded in sRGB by default. On macOS set `WindowColorSpace::DisplayP3`
  to author swatches, text colors, and gradients in Display P3. Metal converts
  decoded sRGB textures as it paints them. GPU snapshots retain the window's
  color profile in the PNG on macOS. Use `supports_window_color_space(app, space)`
  before opening a window and `window_color_space(window)` to read its profile.
  The display determines how much of the selected gamut is visible.
- **Window bounds changes** are available through `window_bounds_changes(window)`.
  Use `observe` or `watch` to react to moves, resizes, or confirmed mode changes.
  Native windows and headless apps coalesce notifications on the app loop.
  Read `window_geometry` and `window_mode` inside the observer for the latest state.
  Wayland reports sizes with the global origin unset.
- **Window visibility** uses `window_visibility(window)` to report
  `WindowVisible` or `WindowHidden` independently of keyboard focus.
  Set `WindowOptions.initially_hidden` to create a window before presenting
  it. The new window leaves focus with the current window and waits for
  `show_window(window)` before building its first frame. It can also be closed
  before showing. In the browser the host still owns the canvas element.
  Check `supports_window_minimize(window)` before offering a minimize command.
  `minimize_window(window)` requests minimization and `show_window(window)`
  requests that the platform bring it back. X11 needs a window manager, and
  Wayland leaves minimization and activation to the compositor. The browser
  does not expose application-controlled minimization.
  Subscribe to `window_visibility_changes(window)` with `observe` or `watch`.
  Notifications run on the app loop after a change and can coalesce when the
  window changes again before delivery. Hidden windows stop requesting frames.
  Pending redraws and `on_next_frame` callbacks run when the window is visible
  again. Timed animations sample the current app clock on their next frame.
  AppKit reports occlusion, Windows reports hidden and minimized windows,
  and X11 reports unmapped and fully obscured windows when the server can
  detect them. On Wayland, suspension requires xdg-shell v6 support from
  both the build headers and compositor. Headless test windows start visible by default.
- **Window activation** uses `active_window(app)` to return the window with
  native keyboard focus, or `null` when focus is outside the app. Use
  `window_is_active(window)` for a single window. `active_window_changes(app)`
  and `window_activation_changes(window)` work with `observe` or `watch` and
  report the final state after a focus transfer. `show_window(window)` asks
  the platform to activate the window. Set `WindowOptions.initially_unfocused`
  to display a new window while leaving keyboard focus where it is on supported
  desktops. `supports_unfocused_windows(app)` checks for that capability.
  X11 uses the window manager's initial focus hint. Wayland leaves focus to the
  compositor, and the browser page manages its own focus. On macOS, a window
  opened unfocused enters requested fullscreen when it first takes focus.
  Headless tests can use
  `test_set_window_active(window, false)` to simulate focus leaving the app.
- **Window lifecycle** uses `on_window_should_close` to allow or veto native
  close requests and requests from `request_window_close`. Install a new
  handler to replace it, or pass `null` to clear it. `close_window` closes
  directly, including after an app confirms a deferred request.
  `window_id(window)` returns the same ID that `on_window_closed` delivers
  after the window has been removed from the app. Use `unobserve_window_closed`
  to cancel the subscription.
  The app still quits after its last window by default. Use `set_quit_mode`
  with `Explicit` to keep running until `quit()`, or use `PlatformDefault`
  for explicit quit on macOS and last-window quit elsewhere. A close observer
  can open a replacement window before the last-window policy runs.
- **Window prompts** use `prompt(window, options, theme, complete)` to draw a
  modal dialog with Moxy controls. `PromptOptions` supplies a title, optional
  detail, severity, and buttons. The callback receives the chosen button's
  zero-based index. Tab stays in the dialog and Escape or `cancel_prompt`
  chooses the first cancel button if present. The initial focus prefers a
  primary button, then a cancel button, then the first non-destructive button.
  Each window can show one prompt at a time. Dismissing it restores the prior
  focus when that control still exists. Closing the window discards the callback.
  The accessibility tree exposes a named dialog with the prompt description
  and its buttons. Background controls stay out of that tree while it is open.
- **File pickers** use AppKit panels on macOS, the Windows shell dialogs, and the
  desktop file chooser portal on Linux. Linux requires an installed file chooser
  portal backend. Wayland parents the picker when the compositor exposes xdg-foreign.
  Use `prompt_for_paths` to select files or directories and `prompt_for_new_path`
  to choose a save destination. Open prompts
  can allow multiple selections. Check `can_select_mixed_files_and_dirs()` before
  allowing files and directories in the same prompt. Each window can have one
  pending request. Both functions return whether the request started and deliver
  a `Result` asynchronously. User cancellation returns an empty list for open or
  `null` for save. `cancel_path_prompt` and window closure discard the callback.
  In the browser, call `prompt_for_paths` from a user action to select one or
  more files. The returned `/imports/` paths are read-only and available to
  the window runtime and image loader for the page session. The mount holds up
  to 256 files and 64 MiB, with a limit of 32 MiB per file. Directory and save
  prompts are currently desktop features.
- **Drag and drop** routes internal payloads and system file or text drops to
  elements by type. Use `drag_item` for an internal source and `drop_types` with
  `on_drop` for a target. Moxy draws the internal preview.
  On macOS, Windows, X11, and Wayland, set `drag_text` to export Unicode text or
  `drag_file` to export an existing file. Relative paths can refer to files in
  the working directory or, on macOS and Linux, packaged application assets.
  Set both fields to offer both formats in a single copy operation.
  Use `system_drag_supported()` before presenting a system drag source. Wayland
  export requires a pointer and version 3 of the compositor's data-device protocol.
- **Painting** supports solid and gradient quads, rounded borders, shadows, text,
  paths with two fill rules, and image textures. `canvas` exposes imperative
  painting alongside declarative elements. A canvas is valid during its draw
  callback.
  Use `paint_layer(canvas, draw)` to group commands at one layer. Nested layers
  paint above their parent, including commands the parent issues after a nested
  call. When two draws in the same layer use the same texture, the renderer can
  batch them by moving a draw past nearby commands with disjoint visible bounds.
  Overlapping commands keep their order within the layer. Draws after the
  outermost callback paint above the group.
  Set `Paint.background` on an element, quad, or path to use
  `linear_gradient(angle, color_stop(from, 0), color_stop(to, 1))`,
  `pattern_slash(color, stripe, gap)`, `checkerboard(color, size)`, or
  `solid_background(color)`. The angle is in degrees clockwise from up.
  Stops are normalized positions and can coincide to make a hard edge.
  A gradient interpolates the window's RGB channels unless its `color_space`
  is set to `GradientSpace::Oklab`.
  Pattern sizes are in logical points and align to the shape's origin.
  Quads also take `Paint.corner_radii`, `Paint.border_widths`, and
  `Paint.border_style`. A positive entry selects the per-corner or per-edge
  record in place of the uniform `radius` or `border`.
  A zero corner radius is square and a zero edge width omits that edge.
  `BorderStyle::Dashed` follows the perimeter around rounded corners,
  with dash lengths proportional to the border width. Corner radii also shape
  the quad's shadows.
  Set `Paint.shadows` to a list of `BoxShadow` values. Each takes a color, a
  two-axis `offset`, a `blur_radius`, a signed `spread_radius`, and an optional
  `inset` flag. Offsets and radii are specified in logical points. Positive
  spread grows an outer shadow or shrinks the opening of an inset shadow.
  Zero blur gives a sharp, antialiased edge. Drop shadows paint in list order
  below the fill, then inset shadows paint in list order between the fill and
  the border. Each shadow uses one GPU instance. Call `paint_drop_shadows` or
  `paint_inset_shadows` to place the corresponding layers directly on a canvas.
  The scalar `shadow`, `blur`, and `shadow_y` fields still paint an outer shadow.
  Build paths with lines, quadratic and cubic Béziers, polygons, and elliptical
  arcs. `add_polygon(path, points, closed)` starts a new contour. Use
  `arc_to(path, radii, rotation_degrees, large_arc, sweep, endpoint)` or
  `relative_arc_to` for an endpoint relative to the current point. The flags
  select the longer arc and the clockwise direction. Negative radii use their
  magnitude. A zero radius draws a line, and small radii grow proportionally
  when needed to connect the two endpoints. Identical endpoints skip the arc.
  Use two arcs to draw a full ellipse. Arcs subdivide to a target chord error
  of a quarter logical point, with a limit of 4,096 segments per arc, and feed
  the same GPU path pipeline as lines and Béziers.
  Use `transform_path(path, transform)` to make an independently editable
  affine copy. `path_transform(degrees, scale_x, scale_y, translation)` scales
  around the local origin, rotates clockwise, then translates. Set the two
  axes on `PathTransform` directly for shear, or call `then_path_transform(a, b)`
  to apply `a` followed by `b`. The copy subdivides the original curves at
  their transformed size. `paint_path` applies its stroke width and clip in
  canvas coordinates.
  Set `PathStroke.width`, `cap`, and `join` for a styled outline. Caps can
  be butt, round, or square. Joins can be miter, miter clip, round, or bevel.
  Set `miter_limit` to control the corner extension. The default is 4.
  `dashes` alternates painted lengths and gaps and repeats an odd-length list
  twice before cycling. An empty or invalid list gives a solid stroke.
  `dash_offset` shifts the pattern along each contour. Lengths are logical points.
  Close contours with `close_path` to join their ends. Use `stroke_path` to
  build a reusable outline for `paint_path` with `FillRule::NonZero`, or use
  `paint_stroked_path` to build and paint it in one call. Moxy computes the
  outline, including dash seams and stroke geometry for curves. The GPU fills
  the outline with the paint's color or gradient. Subpixel
  winding samples smooth the outline's edges and keep overlapping strokes filled.
  Metal and wgpu bin dense paths into 32-device-pixel tiles. Each fragment tests
  the edges that can affect its tile, with a signed winding count for crossings
  shared by the entire tile. Small paths, paths that exceed the binning budget,
  and paths whose edges affect most of the visible area use the full edge list.
  Tiles preserve clipping, gradients, strokes, antialiasing, and painter's order.
- **Text decoration** uses `UnderlineStyle` for straight or wavy underlines
  and `StrikethroughStyle` for strikes. Set `TextFormat.underline` with the
  `Underline` effect or `TextFormat.strikethrough` with `Strike`. Both styles
  take a color and thickness in logical points. In rich text, a zero color
  inherits the text color and a zero thickness uses the font-size default.
  Use `paint_underline` and `paint_strikethrough` to draw from the line's
  top-left point on a canvas. Supply the color explicitly. The canvas default
  thickness is one point. Straight strokes snap to device pixels, with a
  minimum of one device pixel. Wavy underlines keep their phase across adjacent
  rich spans when their resolved color, thickness, and vertical position match.
  Use `paint_underline_with_exclusions` with `UnderlineExclusion{start, end}`
  intervals in absolute canvas X coordinates to leave gaps. Intervals can
  overlap and arrive in any order. Each visible part keeps the phase of the
  original underline and respects the canvas clip and opacity.
  Rich text reserves room below the baseline for the underline.
- **Live surfaces** use `surface_stream()` for a retained source and
  `surface(stream, height, radius, fit)` to mount it. On the UI thread, call
  `present_surface(window, stream, width, height, stride, pixels)` with top-down
  premultiplied RGBA8 bytes. A valid submission snapshots the bytes and requests
  a repaint without rebuilding the view. `paint_surface` draws the same source
  from a canvas, and `clear_surface` releases the current frame.
  On macOS, `corevideo_surface` can supply an IOSurface-backed `CVPixelBuffer`
  for each draw. It supports premultiplied BGRA and full- or video-range NV12
  with BT.601, BT.709, and BT.2020 matrix attachments. Metal samples the planes
  directly and converts NV12 in the shader, defaulting to BT.709 when the
  matrix is unspecified. The renderer retains the buffer
  through GPU completion. Publish ready-to-sample buffers from a pool and call
  `redraw_surface(window)` after replacing the current buffer.
  Run `make -C ui testmacsurface` on macOS to check BGRA and NV12 pixel output.
- **Image clipboard** uses `clipboard_copy_image(window, stream, complete)`
  to copy the current RGBA frame as PNG. `clipboard_paste_image(window, complete)`
  returns a new surface stream through its completion callback. Paste also
  accepts Windows DIB and macOS TIFF images. Text uses `clipboard_write` and
  `clipboard_read`. In browsers, start image operations from a user action
  so the browser can grant clipboard access. Headless apps keep an isolated
  clipboard. Image transfers support up to 64 MiB of encoded data, 8,192
  pixels per edge, and 16,777,216 pixels total.
- **Surface export** uses `write_surface_png(stream.frame, path)` on desktop.
  Retain `stream.frame` before opening a save picker to keep that frame while
  the stream advances. Encoding preserves source dimensions and alpha. The
  function writes synchronously and stages the PNG in the destination directory
  before replacing the selected file. It can run in a `spawn_background_for`
  compute closure.
- **Bitmap loading** queues file reads and decoding on bounded background
  workers in live windows. Requests for the same path share a cache entry.
  When an asset finishes, windows that are waiting repaint. GPU texture
  creation stays on the renderer's thread. `paint_image_state` and
  `paint_image_at_state` report loading, ready, or failed during a draw.
  Call `load_image(window, path)` from a view to build a loading or fallback
  element and rebuild the view when the asset finishes. `reload_image` clears
  a cached result and requests a fresh load. Offscreen snapshots load
  synchronously. File and inline SVGs share these workers through the vector API.
- **Image styles** use `ImageStyle` with `styled_image`, `paint_styled_image`,
  `paint_styled_image_state`, or `paint_styled_image_at_state`. Set
  `grayscale` to convert the sampled colors on the GPU. Set one or more
  positive `corner_radii` to replace the uniform radius, with zero entries
  leaving those corners square. For bitmaps the mask follows the fitted bounds.
  It composes with the canvas clip and opacity. `SvgStyle` supports the same
  appearance settings when tinting or transforming an SVG. Style changes
  reuse the cached image texture and preserve animation timing.
- **Image fitting** applies to bitmap images, SVGs, and surfaces. `Stretch`
  fills the box independently on each axis. `Contain` fits the whole source
  inside the box, and `Cover` fills the box with a centered crop. `ScaleDown`
  centers the source and shrinks it only when needed. `None` draws at the top
  left at the original size and clips to the box. For intrinsic sizing, a
  bitmap or surface pixel occupies one logical point. SVGs use the document
  dimensions in logical points.
- **Intrinsic image elements** use `intrinsic_image(window, path, options)` in
  a view. The default size comes from the decoded bitmap, animation canvas, or
  SVG document. Set a pixel width or height to derive the other dimension from
  the source proportions, or set both to size the box explicitly. The image
  fit controls painting inside that box. Supply `loading` and `fallback`
  functions to mount elements while a file loads or when it fails. Use
  `image_info(window, path)` for the same status and dimensions in a custom
  view. Live views refresh when the asset becomes ready or fails.
- **Animated images** use the same `image` and `paint_image` APIs as still images.
  GIF, APNG, and WebP frames loop at the encoded timing and request repaints
  without rebuilding the view. Playback pauses in inactive windows. Give
  elements distinct IDs for independent playback of the same file.
  Use `paint_image_at` to draw at a specified playhead, including in snapshots.
  Animated sources support up to 4,096 pixels per side, 4,096 frames,
  32 MiB encoded, and 128 MiB of decoded frames. Frame delays have a 10 ms
  minimum. An unspecified delay uses 100 ms.
- **Element animation** retains progress under a nonempty ID unique to the window.
  `with_animation` updates an element before layout on each animated frame, so hit
  testing and accessibility follow the new bounds. Use `animated_canvas` for
  paint-only changes such as SVG transforms. Its frames reuse the laid-out tree.
  An `Animation` takes a duration in seconds, an optional repeat flag, and an
  optional easing function. Use a new ID to restart a mounted animation. Removing
  it from the view releases its clock.
  Use `test_advance` to step a headless window by a known amount of time.
- **Animation sequences** use `with_animations` for layout and `animated_sequence_canvas`
  for painting. Callbacks receive the zero-based stage index and its eased value.
  Each one-shot stage delivers its endpoint before the next begins. A repeating
  stage loops in place. Changing the sequence's durations or repeat flags restarts it.
- **Animation pacing** uses `steps` to divide a stage into equal intervals or
  `max_fps` to cap the frames it requests. Positive `steps` takes precedence.
  A paced animation uses a timer for its next deadline. Repeating stages with
  `synced = true` share the application's phase across windows and remounts.
- **Reduced motion** applies across an app's windows. Use `set_reduce_motion`
  to enable it and `reduce_motion` or `Canvas.reduced_motion` to read it. Timed
  sequences show the final stage, with one-shots at their eased end and loops at
  their eased start. Running springs snap to their targets. Automatic image
  playback holds its current frame until motion resumes.
- **Springs** use `with_spring` for layout and `spring_canvas` for painting.
  Retarget a `SpringAnimation` under the same ID to preserve its position and
  velocity. It starts at its first target by default. Set `initial` and `has_initial`
  to animate on mount. Use `spring_snappy`, `spring_smooth`, or `spring_bouncy`, or
  provide stiffness, damping, and mass. The default configuration is smooth.
  The spring stops requesting frames when its displacement and velocity settle
  within the tolerance set by `epsilon`. `SpringPlayback` can hold the current
  value with or without velocity, snap to the target, or return to the initial value.
  `with_phase_spring` and `phase_spring_canvas` give the callback a shared
  `AnimationPhase` for projecting one spring onto several properties. Use
  `phase_between` to map a subrange and `phase_clamp` where overshoot is unwanted.
- **Spring physics** exposes `spring_step_ramp` for a target with constant velocity
  and `spring_propagator` for applying a shared configuration and time step to
  several spring states. `spring_settle_time` bounds the settling time in seconds.
  `sampled_spring_easing` adapts a damped spring to a timed animation.
- **SVG assets** use `svg` for a file and `svg_data` for inline markup. Both take
  an accessible description, height, and `SvgStyle` for fit, corner radius,
  and optional tint. Canvas drawing uses `paint_svg` or `paint_svg_data`, and
  `paint_image` accepts `.svg` paths. In live windows, the asset workers parse
  and rasterize at the display scale. During a resize the renderer can draw a
  compatible cached raster until the exact size is ready.
  `paint_svg_state` and `paint_svg_data_state` report `Resizing` when a cached
  raster is on screen while the new one is pending. `reload_image` also retries
  an SVG file and discards its cached sizes.
  Moxy computes SVG fit, raster dimensions, and transformed bounds. The
  shared Moxy texture cache tracks image, animation, and SVG textures for
  Metal, wgpu, and WebGPU. GPU shaders apply tint, opacity, and clipping.
  Use `svg_transform` to rotate, scale, or translate the sprite at paint time.
- **Styled text** uses `span` and `rich_label` for a shaped line with multiple
  faces, sizes, and colors. The runs share a baseline. Moxy assigns rasterized
  glyphs to texture pages and packs draw instances for Metal, wgpu, and WebGPU.
  Use `formatted_span` for backgrounds, bold, italic, underline, and strikethrough.
  Use `wrapped_label` to lay out plain text at its assigned width, including
  after flex distribution or a window resize.
- **Text rendering** uses `set_text_rendering_mode(app, mode)` to request
  `DefaultTextRendering`, `GrayscaleTextRendering`, or `SubpixelTextRendering`.
  `text_rendering_mode` reports the request and `window_text_rendering_mode`
  reports the active mode. Subpixel coverage requires an opaque window and
  dual-source GPU blending. macOS, transparent windows, and unsupported devices
  use grayscale. The Windows default follows the ClearType setting. The web
  default is grayscale.
- **Fonts** use `FontFace` in a `TextFormat` to choose a family, a weight from
  100 to 900, slant, and optional comma-separated fallback families and OpenType
  settings such as `calt=0,liga=1`. Use `font_families` to enumerate faces by family
  and `font_metrics` for ascent, descent, leading, cap height, x-height, and units per em.
  `resolve_font` returns a process-local handle to the selected face and its actual
  family. Use `resolved_font_metrics` to measure that same face at any size.
  Call `register_font` for a bundled or local font file, or `register_font_data`
  for font bytes. Registration lasts for the process. Call on the UI thread and
  invalidate affected windows when registering a font after they are visible.
- **Glyph metrics** are available from `shape_line` for an unwrapped line of
  `TextSpan` values. It reports the line size and baseline, plus the resolved
  family, glyph ID, UTF-8 cluster range, direction, origin, advance, and ink bounds
  of each glyph. Coordinates are logical points measured from the line's top
  left. An unmapped glyph has `-1` for both cluster offsets. Glyph IDs are local
  to the resolved typeface. Bounds can be empty for
  whitespace or bitmap-only glyphs whose backend supplies no outline bounds.
  `glyph_for_char` maps a Unicode scalar in a resolved face's character map and
  gives its advance and ink bounds relative to the glyph's baseline origin.
  Missing glyphs have ID `0`. This lookup uses the selected face's own cmap.
- **Accessibility** publishes roles, labels, values, focus, and actions through
  Cocoa, AT-SPI, and Windows UI Automation. Set `element.access` on custom elements to expose their
  meaning. The standard controls provide slider values and editable text with
  selections. On Linux, AT-SPI clients can query visible character and range
  rectangles or locate the grapheme at a point. These queries use the editor's
  shaped lines and clipping. Wayland supplies window-relative coordinates.
  On macOS, AppKit text queries use UTF-16 offsets, screen-space range bounds,
  and the editor's visible graphemes and visual lines. The insertion point
  follows the same side of a soft wrap as the painted caret.
  On Windows the editor publishes grapheme positions, visible
  bounds, and wrapped line boundaries from its layout. UI Automation can use
  these for range rectangles and hit testing, including right-to-left runs.
  During IME composition the editor exposes its committed value and selection.
- **Headless apps** use `run_headless(scenario)` to exercise the normal app,
  window, focus, action, and entity APIs with virtual windows and an isolated
  clipboard. The runner closes its windows and returns the scenario's status.
  Open windows with `open_window` and drive them with `test_click`,
  `test_dispatch`, `test_resize`, and `test_set_visible`.
  Use `test_click_at(window, point, button, modifiers)` to click at a window
  coordinate. Clicks at the same point use the virtual clock to count
  successive presses.
  `test_keystrokes(window, "secondary-k r")` parses keymap syntax and sends
  key presses, text commits, and releases through normal input handling. It
  returns how many keys were pressed, or a parse or test-loop error. Both
  keyboard helpers require an active test window. Physical
  codes and shifted symbols use a US keyboard mapping. Use
  `test_type_text(window, "東京")` for a single Unicode text commit.
  Both helpers drain ready work in a managed headless app.
  `test_run_until_parked(app)` runs ready timers and background work and settles
  views at the current virtual time. Future timers and requested frames wait
  for an explicit advance.
  `test_time` reads the
  virtual clock. Each `test_advance_app(app, seconds)` runs due timers in
  deadline order, executes queued background work under the test driver,
  delivers one frame to visible windows, and settles their views and immediate
  work. Use zero seconds to pump work and one frame at the current time.
  The call returns false for invalid steps or if it reaches the work limit.
  `test_pending_path_prompt(window)` inspects an open or save picker request,
  including its options. An ID of zero means no picker is pending.
  `test_answer_path_prompt(window, id, Ok(paths))` selects paths or cancels with
  an empty list. Pass `Err(message)` to simulate a picker failure. Responses run
  the normal completion callback. The headless picker supports mixed file and
  directory selections. A closed window or stale ID rejects the reply.
  `test_set_displays(app, displays)` queues a virtual display topology.
  `test_set_window_display(window, id)` assigns a window to a virtual display.
  ID zero follows the primary display or the first connected display when none
  is marked primary. A window returns to that default when its assigned display
  disconnects. Pump the test app to deliver the topology and window display
  signals. Virtual displays leave the window's logical size unchanged.
  Use `test_window`, `test_app_window`, and `test_advance` for an isolated view.
  `snapshot` renders a virtual window onto an offscreen GPU texture and writes
  a PNG. Linux snapshots can run without a display server.

View callbacks run on the main thread. A view tree is retained through input
dispatch and rebuilt after invalidation or resizing. Animation uses the platform
display link on macOS and wgpu FIFO presentation on Linux. It reuses the
tree between changes. Both renderers batch adjacent paint commands by texture
in painter's order, keep multiple frames in flight, and cache decoded images,
glyph masks, and color glyphs as textures.
Metal caches up to four horizontal coverage variants per monochrome glyph for
placement at quarter-device-pixel increments.

## WebGPU renderer

The experimental browser renderer compiles the Moxy scene, path tiler, and
glyph atlas to WebAssembly and shares the desktop wgpu instance format and
WGSL shader. It uses the Linux text shaper. The browser host fetches font
files and registers their bytes with
the Wasm module before drawing text. The browser test reads pixels back from
the GPU to check the shared desktop paint scene, glyph clipping, and painter
order across atlas pages. It also checks that identical frames reuse the atlas.

The browser host supports one canvas window opened through `run` and
`open_window`, with shared flex, grid, and block layout and Moxy focus, pointer,
scroll, and keyboard routing. It uses browser frame callbacks and timers, a
positioned text input proxy for composition and clipboard events, and an ARIA
mirror for control semantics. Kitchen Sink exercises these APIs through its
shared Controls, Renderer, Layout, and Language views. Its executable language
examples run in isolated Web Workers.

The optional threaded build moves the Moxy window runtime and WebGPU renderer
to a dedicated worker using `OffscreenCanvas`. The browser page forwards input
and exposes accessibility semantics. `spawn_background_for` runs work in the
same thread pool implementation used on desktop and delivers results to the Moxy
window worker. The threaded build also runs Moxy Futures in the Language examples.

Image paths are fetched from the same origin, relative to the Wasm module.
Moxy tracks pending requests and caches decoded files and inline SVGs. Reloading
invalidates the previous request so a late response cannot replace the current image.
The browser backend composites JPEG, PNG, GIF, WebP, file and inline SVGs,
and premultiplied RGBA `SurfaceStream` frames through the shared GPU shader.
GIF, APNG, and animated WebP use the desktop frame scheduler. The browser
pixel test also exercises asset reload and updates to a live texture.
Install Zig and the `wasm32-wasip1` Rust target, then serve the build from the
workspace root and open `http://127.0.0.1:8080` in a WebGPU browser.

```sh
rustup target add wasm32-wasip1
make -C ui webtest
python3 -m http.server --bind 127.0.0.1 --directory ui/build/web 8080
```

## Upstream coverage

Remaining GPUI parity includes additional platform services and broader test APIs.

The port tracks the upstream [Zed GPUI sources](https://github.com/zed-industries/zed/tree/3ee90a227820625a1ab22dfb22b665a82dcf0d39/crates/gpui).
