# State and events

This tutorial builds [`examples/counter.mxy`](../../examples/counter.mxy): a
count and two buttons that change it.

![The counter window after three clicks: "Clicked 3 times" above the Add one and Reset buttons](../images/counter.png)

```sh
../moxy/build/moxy build -Isrc examples/counter.mxy -o build/examples/counter
./build/examples/counter
```

## The program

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

## State is an ordinary value

`Counter` is a `ref struct`: a value that is shared, not copied, when you pass
it around. `main` makes one, and the view and both button actions capture that
same counter. Moxy frees it when nothing refers to it any more.

The view reads the state each time it runs. `"Clicked \(counter.count) times"`
puts the current count into the label.

## Buttons

`button(window, id, title, theme, action)` makes a button. The `id` has to be
unique within the window and stay the same from one build of the view to the
next: Moxy UI uses it to remember which button the pointer is over, which one
is pressed, and which one has keyboard focus.

`ControlTheme` gives the colors for the standard controls: text, fill, the
fills for hover and press, the border, and the accent used for focus.

The action runs when the button is clicked. Tab moves keyboard focus between
the two buttons, and Space or Return presses the focused one. A window shortcut
on one of those keys takes it from the button instead; [Text input](input.md)
binds Return that way.

## Invalidate

Changing `counter.count` does not redraw anything by itself. `invalidate(window)`
tells the window its view is out of date; the window runs the view again before
the next frame and draws the new tree. Leave it out and the count still goes
up, but the label keeps showing the old number until something else makes the
window rebuild.

## Rows and gaps

`row()` is a `div()` that lays its children out left to right. `style.gap`
puts space between the children: 16 points between the label and the buttons,
8 points between the two buttons.

## Next

[Layout](layout.md) covers rows, columns and grids in more detail.
