# Lists and scrolling

This tutorial builds [`examples/list.mxy`](../../examples/list.mxy): a column
of 40 notes that scrolls, next to a list of 100,000 rows that builds only the
rows you can see.

![The lists window: a scrolling pane of notes on the left and a long striped list of rows on the right](../images/list.png)

```sh
../moxy/build/moxy build -Isrc examples/list.mxy -o build/examples/list
./build/examples/list
```

## A column that scrolls

```mxy
// an ordinary column that scrolls: every child is built and laid out
Element notes(float height) {
  Element pane = div();
  pane.id = "notes";
  pane.style.overflow = Overflow::Scroll;
  pane.style.height = px(height);
  pane.style.gap = 8;
  pane.style.padding = inset(12, 12);
  pane.style.paint = Paint{ .fill = rgb(0xffffff), .radius = 8, .border = 1, .stroke = rgb(0xd3d9e4) };
  for i in 0..40 {
    child(pane, label("Note \(i + 1)", 14, Font::Regular, ink()));
  }
  return pane;
}
```

Three things make an element scroll:

- `style.overflow = Overflow::Scroll`, so content that does not fit is clipped
  and can be scrolled.
- A size smaller than the content. Here the height is fixed; it could also come
  from `grow` in a column of fixed height.
- A stable `id`. The window keeps each scroll position under the element's id,
  so the position survives when the view is built again.

The pane scrolls with the wheel or trackpad and shows a scrollbar while its
content overflows. You can drag the thumb or click the track.

`style.paint` takes a whole `Paint` too: a fill, a corner `radius`, and a
`border` width with its `stroke` color.

## A long list

The notes pane builds all 40 labels every time the view runs. That is fine
for 40 and not for 100,000. `virtual_list` builds only the rows in view, plus
one on each side:

```mxy
// one row of the long list; only the rows in view are built
Element entry(int index) {
  Element line = row();
  line.style.align = Align::Center;
  line.style.padding = inset(12, 0);
  line.style.paint.fill = index % 2 == 0 ? rgb(0xffffff) : rgb(0xeef1f6);
  child(line, label("Row \(index + 1)", 14, Font::Regular, ink()));
  child(line, grow(div(), 1));
  child(line, label("index \(index)", 13, Font::Mono, quiet()));
  return line;
}
```

```mxy
        Element rows = virtual_list(window, "rows", count, 32, height, (int i) => entry(i));
```

The arguments are the window, an id, the number of rows, the height of every
row in points, the height of the visible area, and a function that builds row
`i`, counting from zero. The list sets each row's height, so `entry` does not.

## Filling the window

```mxy
        // the panes fill the window below their headings
        float height = max(80, window.viewport.h - 72);
```

`window.viewport` is the window's content area. The view runs again when the
window is resized, so both panes follow its height. The 72 points are the
padding, the heading and the gap above each pane.

## Rows of different heights

When rows are not all the same height, use `measured_list` with a
`list_state(count, estimated_height)` kept in your state. It measures rows as
they come into view, can jump to a row with `list_scroll_to`, and can follow
the end of a list that grows, like a log. See the Virtual lists entry in the
[framework reference](../framework.md).

## Next

[Text input](input.md) adds a text field and a list that grows.
