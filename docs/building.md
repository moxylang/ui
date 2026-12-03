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

Build the Rust and scene libraries the `-L` flag points at with `make -C ../ui`
first. A dependency's `cflags` and `ldflags` do not carry over to your project,
which is why it repeats ui's. `moxy build` and `moxy run` in your project
compile ui's platform sources (the `sources` in ui's `moxy.yaml`) into the
program, and so do `moxy test` and `moxy build` or `moxy run` on a single file
of the project, so a test that includes `ui.mxy` links. Tests and single files
need a Moxy compiler newer than 0.4.0, which left those sources out.

On Linux and Windows, ui's `moxy.yaml` does not list the platform sources.
Build them into `libplatform.a` with `make -C ../ui platform`, compile ui's
Moxy sources into your program by putting `../ui/src` on the include path, and
link the platform archive, then `libmoxysvg.a` and `libmoxyscene.a`, then the
system libraries. On Linux, with Wayland:

```sh
make -C ../ui platform
mkdir -p build/linux
../moxy/build/moxy emit -I../ui/src src/main.mxy -o build/linux/app.c
cc -std=c11 -O2 build/linux/app.c ../ui/build/linux/libplatform.a \
  ../ui/build/svg/release/libmoxysvg.a ../ui/build/svg/release/libmoxyscene.a \
  $(pkg-config --libs x11 xrender xcursor xrandr xkbcommon gdk-pixbuf-2.0 atspi-2 gio-2.0 \
    wayland-client wayland-cursor) -lm -pthread -o build/linux/app
```

With `MOXY_WAYLAND=0` the archive is in `build/linux-x11` and the Wayland
packages drop out. On Windows it is in `build/windows/<target>`, the Rust
libraries in `build/svg/<target>/release`, and the compiler and system
libraries are `WINDOWS_CC`, `WINDOWS_CFLAGS` and `WINDOWS_LIBS` from
`platform/windows/build.mk`.
A Makefile can set `MOXY_UI_ROOT = ../ui` and include
`../ui/platform/svg/build.mk` and `../ui/platform/linux/build.mk` (or
`platform/windows/build.mk`) for `MOXY_NATIVE_LIBS`, `MOXY_LINUX_OUT`,
`MOXY_UI_LIBS` and the Windows variables, as the Kitchen Sink's Makefile does.
`make -C ui` alone builds `libmoxyui.a`, which already contains ui's Moxy code;
it is for C programs, not for a Moxy program that includes `ui.mxy`.
