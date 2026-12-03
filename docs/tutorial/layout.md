# Layout

This tutorial builds [`examples/layout.mxy`](../../examples/layout.mxy): a
toolbar, a sidebar, and a content area with a grid of cards.

![The layout window: a dark toolbar, a sidebar listing Inbox, Drafts, Sent and Archive, and six cards in three columns](../images/layout.png)

```sh
../moxy/build/moxy build -Isrc examples/layout.mxy -o build/examples/layout
./build/examples/layout
```

## Columns and rows

`div()` lays its children out top to bottom, `row()` left to right. The window
is a column with the toolbar above a row, and the row holds the sidebar and
the content:

```mxy
        Element body = grow(row(), 1);
        children(body, [sidebar(), content()]);

        Element root = div();
        root.style.paint.fill = rgb(0xf7f8fb);
        return children(root, [toolbar(), body]);
```

`grow(element, 1)` lets an element take the space its parent has left over.
The body grows to fill the window below the toolbar. Inside the body, the
sidebar has a fixed width and the content grows to take the rest.

Children stretch across their parent by default, so the sidebar is as tall as
the body and the toolbar is as wide as the window.

## Sizes, padding and gaps

```mxy
Element sidebar() {
  Element side = div();
  side.style.width = px(150);
  side.style.gap = 6;
  side.style.padding = inset(16, 16);
  side.style.paint.fill = rgb(0xe8ecf3);
  for name in ["Inbox", "Drafts", "Sent", "Archive"] {
    child(side, label(name, 14, Font::Regular, ink()));
  }
  return side;
}
```

`px(150)` is a length in points; `percent(50)` is half the parent.
`style.padding` is the space inside the element's edges and `style.gap` the
space between its children. A gap only goes between children, never before
the first or after the last; that space comes from padding.

## Alignment

```mxy
Element toolbar() {
  Element bar = row();
  bar.style.align = Align::Center;
  bar.style.gap = 12;
  bar.style.padding = inset(20, 12);
  bar.style.paint.fill = rgb(0x202844);
  child(bar, label("Layout", 18, Font::Semibold, rgb(0xffffff)));
  child(bar, grow(div(), 1));
  child(bar, label("rows, columns, gaps, padding, grid", 13, Font::Regular, rgb(0xb8c2da)));
  return bar;
}
```

`style.align` places children across the direction of the layout. In a row
that is vertical, and `Align::Center` lines up the two labels of different
sizes on their middles. The empty `grow(div(), 1)` between them takes the
free space and pushes the second label to the right edge. `style.justify`
places children along the direction of the layout: `Justify::Between`,
`Justify::Center` and the rest.

## Grids

```mxy
  // three equal columns; the six cards fill them row by row
  Element cards = grid(3);
  cards.style.gap = 10;
  uint32_t[] fills = [rgb(0xd2e9e4), rgb(0xe5ebf6), rgb(0xf0e7f6)];
  for i in 0..6 { child(cards, card("Card \(i + 1)", fills[i % 3])); }
```

`grid(3)` makes three columns of equal width. Children go into the next free
cell, left to right and then down. `style.gap` sets the space between both rows
and columns.

When the columns are not equal, describe each one with `grid_tracks`:

```mxy
  // a fixed column for names and a flexible one for values
  Element facts = grid_tracks([track(grid_px(90)), track(fr(1))], []);
  facts.style.column_gap = px(12);
  facts.style.row_gap = px(6);
```

The first column is 90 points wide. `fr(1)` is one share of the space that is
left, here all of it. Two columns of `fr(1)` and `fr(2)` would split it one
third and two thirds. The second list describes rows; leaving it empty sizes
each row to its content. `column_gap` and `row_gap` set the two gaps
separately.

Tracks can also be `minmax(min, max)`, `fit_content(length)`,
`min_content()` and `max_content()`, and `grid_place` puts an element in a
particular cell or makes it span several. See the Grids entry in the
[framework reference](../framework.md).

## Next

[Lists and scrolling](lists.md) shows content that is taller than its window.
