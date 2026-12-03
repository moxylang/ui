# Building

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

On macOS, a project depends on Moxy UI through its `moxy.yaml`, with a path
to the checkout, and links the frameworks that ui's own `moxy.yaml` lists:

```yaml
build:
  cflags: "-Wall -Wextra -fobjc-arc"
  ldflags: "-L../ui/build/svg/release -lmoxysvg -lmoxyscene -framework AppKit -framework Metal -framework CoreText -framework QuartzCore -framework ImageIO -framework CoreVideo -framework Carbon"

dependencies:
  moxyui:
    path: "../ui"
```

On Linux and Windows, build the UI archive with Make and link it into your
program. Native callers link the matching `libmoxysvg.a` and `libmoxyscene.a`
after the UI archive.
