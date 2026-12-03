# Platforms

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
