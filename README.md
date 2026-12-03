# Moxy UI

Native desktop UI for [Moxy](https://github.com/moxylang/moxy). A window's view
is a function that builds a tree of elements; state lives in ordinary Moxy
values, and you call `invalidate` when it changes. Layout (flex, grid, block),
text, controls, focus, scrolling and accessibility are written in Moxy.

Runs on macOS (AppKit and Metal), Linux (Wayland or X11, Vulkan) and Windows
(Win32, Direct3D 12 or Vulkan), with an experimental WebGPU build for browsers.

Tutorials and docs are at [ui.moxy.codes](https://ui.moxy.codes), and in
[`docs/`](docs) here.

## Hello

```mxy
#include "ui.mxy"
using ui;

int main() {
  return run((App app) => {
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

## A counter

State is a `ref struct` the view reads. A button's action changes it and asks
the window to draw again.

```mxy
#include "ui.mxy"
using ui;

ref struct Counter { int count; }

ControlTheme theme() {
  return ControlTheme{
    .text = rgb(0x17243d), .quiet = rgb(0x53627d), .fill = rgb(0xffffff),
    .hover = rgb(0xe9eef8), .pressed = rgb(0xd8e3f4), .stroke = rgb(0xd3d9e4),
    .accent = rgb(0x2c6e64), .on_accent = rgb(0xffffff),
  };
}

int main() {
  Counter counter = Counter{};
  return run((App app) => {
    open_window(app, WindowOptions{ .title = "Counter", .width = 320, .height = 200 },
      (Window window) => {
        Element root = div();
        root.style.padding = inset(24, 24);
        root.style.gap = 16;
        root.style.paint.fill = rgb(0xf4f5f8);
        child(root, label("Clicked \(counter.count) times", 22, Font::Semibold, rgb(0x17243d)));

        Element buttons = row();
        buttons.style.gap = 8;
        child(buttons, button(window, "add", "Add one", theme(), () => {
          counter.count++;
          invalidate(window);
        }));
        child(buttons, button(window, "reset", "Reset", theme(), () => {
          counter.count = 0;
          invalidate(window);
        }));
        child(root, buttons);
        return root;
      });
  });
}
```

Both are in [`examples/`](examples).

## Install

On macOS, with the `moxy` compiler, the Xcode command line tools and Rust 1.85
or later (`cargo`, for SVG and animated images):

```sh
moxy new hello && cd hello
moxy add moxyui
```

Then `#include "ui.mxy"` in `src/main.mxy` and `moxy run`. The first build
compiles ui's Rust and scene libraries inside `packages/moxyui`, which takes a
minute or two and fetches the Rust crates; later builds reuse them. `moxy test`
works the same way, so tests can include `ui.mxy` and use its headless helpers
(`run_headless`, `test_window`, `test_click`).

Linux and Windows builds don't go through `moxy add` yet: see
[docs/building.md](docs/building.md).

## Build

To work on ui itself:

```sh
make          # the library
make test
moxy build -Isrc examples/counter.mxy -o counter   # macOS: moxy.yaml adds the platform code
```

## More

- [docs/tutorial](docs/tutorial/README.md): five short programs, from a window to a text field
- [docs/framework.md](docs/framework.md): the full API, area by area
- [docs/platforms.md](docs/platforms.md): what each backend uses
- [docs/web.md](docs/web.md): the WebGPU build
- [docs/building.md](docs/building.md): toolchains and packages per platform

MIT licensed.
