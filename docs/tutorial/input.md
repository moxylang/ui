# Text input

This tutorial builds [`examples/todo.mxy`](../../examples/todo.mxy): a text
field and a list. Type something, press Return or click Add, and it goes on the
list.

![The to do window: a text field holding "Call Sam", an Add button, and two items below](../images/todo.png)

```sh
../moxy/build/moxy build -Isrc examples/todo.mxy -o build/examples/todo
./build/examples/todo
```

## The state

```mxy
ref struct Todo {
  TextInput draft;
  string[] items;
}
```

A `TextInput` holds what is in a text field: the text, the selection, the undo
history. It is a `ref struct` like the counter in [State and
events](state.md), so it lives in your state, outside the view, and the field
edits it in place. `text_input("")` makes an empty one.

```mxy
  Todo todo = Todo{ .draft = text_input(""), .items = [] };
```

## The field

```mxy
        Element field = grow(text_field(window, "draft", todo.draft, "Something to do", theme()), 1);
        Element entry = row();
        entry.style.gap = 8;
        children(entry, [field, button(window, "add", "Add", theme(), () => add(window, todo))]);
```

`text_field(window, id, input, hint, theme)` makes a one-line field. The hint
shows while the field is empty. Like a button, the field needs a stable id;
that is how it keeps keyboard focus from one build of the view to the next.

The field handles typing, selection with the mouse and keyboard, copy and
paste, undo and redo, and input methods for languages that compose characters.
You read the text from `todo.draft.value`.

## Adding an item

```mxy
// moves the draft into the list and starts a new, empty one
void add(Window window, Todo todo) {
  string text = todo.draft.value.trim();
  if (text.len == 0) return;
  todo.items.push(text);
  todo.draft = text_input("");
  invalidate(window);
}
```

Replacing `todo.draft` with a new, empty `TextInput` clears the field; the next
build of the view passes the new one to `text_field`.

## Return

```mxy
        // Return adds too, wherever focus is in the window
        bind(window, KeyReturn, 0, () => add(window, todo));
```

`bind(window, key, modifiers, action)` runs an action when a key is pressed in
the window. A one-line field does not use Return itself, so the key reaches
the binding. The binding also runs before a focused button's own handling: with
focus on Add, Return runs the binding rather than pressing the button, which
here does the same thing, and Space still presses the button. A text area
would keep Return for new lines. For shortcuts with names, contexts and
keymaps, see the Actions and keymaps entry in the
[framework reference](../framework.md).

## The list

```mxy
        Element list = div();
        list.style.gap = 6;
        for i, item in todo.items {
          child(list, label("\(i + 1). \(item)", 15, Font::Regular, rgb(0x17243d)));
        }
        if (todo.items.len == 0) {
          child(list, label("Nothing yet", 15, Font::Regular, rgb(0x53627d)));
        }
```

The view builds the list from the state each time it runs, so adding an item
and invalidating is all it takes to show it.

For more than a line of text, `text_area(window, id, input, hint, height,
theme)` makes a multi-line editor that wraps and scrolls.

## Where next

The [framework reference](../framework.md) covers the rest: actions and
keymaps, menus, tooltips, drag and drop, images and SVG, painting on a canvas,
animation, and testing views without a display.
