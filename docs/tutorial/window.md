# Your first window

This tutorial builds [`examples/hello.mxy`](../../examples/hello.mxy): a window
with one line of text in it.

![The hello window: a dark blue window with the text "Hello from Moxy"](../images/hello.png)

## Get the code

Moxy UI builds with the compiler from a `moxy` checkout next to it, so clone
both into the same directory. You also need Rust 1.85 or later, which builds
the SVG and animated image library.

```sh
git clone --recursive https://github.com/moxylang/moxy
git clone https://github.com/moxylang/ui
make -C moxy
cd ui
make
```

## Build and run

From the `ui` directory:

```sh
../moxy/build/moxy build -Isrc examples/hello.mxy -o build/examples/hello
./build/examples/hello
```

`-Isrc` lets the program include `ui.mxy`. On macOS, `moxy.yaml` adds the
AppKit and Metal code and the frameworks to link. Linux and Windows need more
packages; see [Building](../building.md).

## The program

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

`#include "ui.mxy"` brings in the whole library, and `using ui;` lets you call
its functions without the `ui::` prefix.

`run` starts the app and calls its closure once the app is ready. It returns
when the last window closes, and its result is the program's exit code.

`open_window` takes the app, the window's options and a view. The options set
the title and the size of the content in points. The view is a function from
the window to an `Element`: the tree of elements the window shows. Moxy UI
calls it to draw the first frame, and again whenever the window needs a new
tree, for example after a resize.

## Elements

`div()` makes an element that lays its children out in a column. Every element
has a `style`:

- `style.padding = inset(24, 24)` puts 24 points of space inside the edges, the
  first number left and right, the second top and bottom.
- `style.paint.fill = rgb(0x202844)` fills the element with a color. `rgb`
  takes a hex color; `rgba(color, alpha)` adds transparency.

`label(text, size, font, color)` makes a line of text. The fonts are
`Font::Regular`, `Font::Semibold`, `Font::Mono` and `Font::Display`.

`child(parent, element)` adds an element to the end of the parent and returns
the parent. `children(parent, [a, b, c])` adds several.

The root element fills the window, so the background color covers all of it.

## Next

The window never changes. [State and events](state.md) adds a value the view
reads and buttons that change it.
