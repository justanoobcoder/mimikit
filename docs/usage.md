# Writing an app

Include `<mimikit/mimikit.hpp>` and link with the `mimikit` pkg-config module. C++23 is needed. The headers document
every type and function, and `ninja -C build api-docs` makes a reference of them; this page
shows how they fit together.

To compile faster, precompile a header that includes `<mimikit/mimikit.hpp>`, such as with Meson's `cpp_pch`. With
GCC in a debug build, this saves about 0.3 s of the 1.7 s that `demo/hello.cpp` takes.

`demo/settings.cpp` is an app that uses most widgets. `demo/preferences.cpp` is a settings window with a sidebar, cards
and tables to edit. `demo/inbox.cpp` is a mail window with a toolbar, a search field, a list with
headings and a dialog that writes a message.
`demo/files.cpp`, a file browser that only reads, shows background jobs, context menus and typing to go to a row.
`demo/mail_settings.cpp` is a settings dialog with a sidebar, which exports to a file and imports from it,
and has accounts that are sorted by dragging.

```cpp
#include <cstdlib>
#include <iostream>
#include <string>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

int main() {
  auto app = ui::App::Create({.id = "dev.example.hello"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<std::string> name("world");

  app->OpenWindow({.title = "Hello", .size = {.width = 480, .height = 320}}, [name] {
    return ui::Column({.gap = 12, .padding = 16},
                      ui::Text("Greeting", {.size = 24, .weight = 700}),
                      ui::Text([name] { return "Hello, " + name.get(); }));
  });
  return app->Run();
}
```

## Signals

A `Signal<T>` holds state. It is a cheap handle whose copies share the value, so lambdas capture it by value.
`get` reads and subscribes, `Peek` only reads, `set` replaces and `Update` changes in place.

```cpp
const ui::Signal<int> count(0);
const ui::Computed<std::string> label([count] { return std::to_string(count.get()) + " files"; });
const ui::Effect log([label] { std::cout << label.get() << '\n'; });
count.set(2);  // Prints "2 files".
```

- A `Computed<T>` derives a value. It is computed when read, and again only after what it read has changed.
- An `Effect` runs at once, and again whenever something it read has changed, until it is destroyed.
- A `Batch` holds effects back until it ends, so that several changes become one update. Handlers, tasks and builders
  already run in one.
- `Untracked` reads without subscribing.
- A signal whose value holds its own handle is a reference cycle and leaks.

## Props

The properties of widgets that may change are `Prop<T>`: a constant, a signal, a computed or a function. The widget
follows the last three; nothing else of the tree is built or measured again.

```cpp
ui::Text("fixed");
ui::Text(name);                                       // A Signal<std::string>.
ui::Text([count] { return std::to_string(count.get()); });
ui::Text("warning", {.color = ui::Color{.red = 1}});
ui::Text("12:30", {.size = 11, .family = "monospace"});
```

## Buttons and focus

`Button` calls `on_click` for a click, Enter or Space. Handlers change signals, and the widgets that follow them update:

```cpp
ui::Button({.label = "Clear",
            .on_click = [name] { name.set(""); },
            .disabled = [name] { return name.get().empty(); }});
```

The most important button of a window or a dialog can have `.kind = ui::ButtonKind::kPrimary`, which gives it the accent
color. `ui::ButtonKind::kFlat` has no background until the pointer is on it, as the buttons of a toolbar have. Of buttons
that switch between views, `.selected` marks the one that is shown:

```cpp
ui::Button({.label = "Unread",
            .on_click = [view] { view.set(View::kUnread); },
            .selected = [view] { return view.get() == View::kUnread; },
            .kind = ui::ButtonKind::kFlat});
```

`Clickable({.on_click = ...}, child)` makes any content behave like a flat button, for what an icon and a label cannot
show.

Tab and Shift+Tab move the focus through the widgets that take input, in the order they were given, skipping disabled
ones. A list whose rows can be selected is a stop, in which the arrow keys move, and so are the controls in its rows.
When the focused widget is disabled or removed, the next Tab goes on from where it was.

## Checkboxes and switches

`Checkbox` and `Switch` show a `Signal<bool>` and change it: a click on them or their label, or Space, flips it, and
setting it changes what is shown. Enter is left to the widgets around them. Use a switch for a setting that applies at
once, and a checkbox for a choice that something else, such as a button, takes up later. The knob of a switch slides to
its new side.

```cpp
const ui::Signal<bool> agreed(false);
ui::Column({.gap = 8},
           ui::Switch({.on = wifi, .label = "Wi-Fi"}),
           ui::Checkbox({.checked = agreed, .label = "I agree to the terms"}),
           ui::Button({.label = "Continue", .disabled = [agreed] { return !agreed.get(); }}));
```

The box and the pill are a few pixels in from the edge of their widget, which leaves room for the focus ring.

## Sliders

`Slider` shows a `Signal<double>` in a range and changes it. A press anywhere on it moves the knob there, and it can be
dragged, also outside of the slider. With the focus, the arrow keys move by a step, Page Up and Page Down by ten, and
Home and End go to the ends. The wheel scrolls what is around it.

```cpp
const ui::Signal<double> volume(50);
ui::Slider({.value = volume, .max = 100, .step = 1})
```

With a `step`, the values are `min` plus whole steps, and `max`. Without one any value can be dragged to, and the keys
move by a hundredth of the range. A value of the app that is out of range is shown at an end and not changed.

## Progress

`ProgressBar` shows how much of something is done, from 0 to 1. Give it a `std::optional<double>`: `std::nullopt`
means that the amount is unknown, and shows a part that moves back and forth.

```cpp
const ui::Signal<std::optional<double>> done(std::nullopt);
ui::ProgressBar({.value = done})
```

## Images

`Image` shows a PNG, JPEG, GIF, WebP or SVG, told apart by their content, from a file or from memory. It plays an animated
GIF or WebP:

```cpp
const ui::ImageSource photo = ui::ImageSource::File("/usr/share/backgrounds/a.jpg");
ui::Image(photo, {.size = ui::Size{.width = 160, .height = 90}, .fit = ui::Fit::kCover, .alt = "A lake"});
```

An `ImageSource` is a cheap handle: its copies share what has been decoded. So keep one for an image that is shown many
times, such as an icon in a list, and it is decoded once for each size. Every call of `File` or `Bytes` makes a new
source, which reads and decodes again. SVG text, `<image>` and `<pattern>` are not drawn.

Decoding happens on a worker, when the image is first painted, at the size it is shown at. Give an image a `size`, so
that nothing around it moves when it arrives, and so that only those in view are decoded. If it cannot be decoded, the
`alt` text is shown in its place; the app is not told of an error.

An animation plays on its own, as often as the file says, and then stays on its last frame. It moves only while it is
seen: scrolled out of view or in a hidden window it costs nothing, and goes on from where it was. There is no way to
pause one. An `Icon` shows its first frame.

`Icon` is a small square in the color of the text, made from the shape of an image: only its alpha counts, so any
single-color icon works, in light and dark. An SVG is drawn to the exact pixels of the screen, so it is the format to
use. A string literal does:

```cpp
const ui::ImageSource plus = ui::ImageSource::Bytes(
  R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16">
       <path d="M7 2h2v5h5v2H9v5H7V9H2V7h5z"/>
     </svg>)");
ui::Row({.gap = 8}, ui::Icon(plus), ui::Text("New file"));
```

`Button`, `MenuButton` and `MenuItem` take one as `.icon`, which they show before the label and grey out with it. A
button with an icon and no label should have a `Tooltip` that says what it does:

```cpp
ui::Tooltip(ui::Button({.icon = plus, .on_click = New}), "New file")
```

## Choosing from a list

`Select` shows one of several texts and opens a popup with all of them. `selected` is the place of the chosen one, or -1:

```cpp
const ui::Signal<int> size{0};
ui::Select({.items = std::vector<std::string>{"Small", "Large"}, .selected = size});
```

For a few short choices, `Segmented` shows all of them side by side. It takes the same `selected`:

```cpp
ui::Row({}, ui::Segmented({.items = {"Small", "Medium", "Large"}, .selected = size}));
```

With the focus, Left and Right choose the one beside. It stays on one line and does not shrink.

In the list of a `Select`, typing goes to the item that starts with what was typed, ignoring case and Vietnamese and
other Latin diacritics, so "da n" finds "Đà Nẵng". A `ListView` does the same if `.text` tells it the text of each item.

## Light and dark

The widgets are light or dark as the user prefers, and follow when that changes. `AppOptions::color_scheme` forces
`kLight` or `kDark`; a signal there lets the app have a setting for it. A `Text` without a color of its own follows too.

The colors of the theme have names, which a `Text`, an `Icon` and a `Box` take, and which follow the theme by
themselves:

```cpp
ui::Text("Saved a minute ago", {.color = ui::ThemeColor::kSecondaryText});
```

`AppOptions::accent` replaces the blue of what is on, selected or focused. Choose one that stands out in light and dark.
`AppOptions::background` replaces the color of the windows, and the buttons, fields, cards and lines on them move along.
The text does not, so a dark background needs the dark scheme:

```cpp
ui::App::Create({.id = "dev.example.notes",
                 .color_scheme = ui::ColorScheme::kDark,
                 .background = ui::Color{.red = 0.05F, .green = 0.05F, .blue = 0.07F}});
```

For other colors of its own, an app asks `App::dark`:

```cpp
ui::Text("warning", {.color = [dark = app->dark()] {
  return dark.get() ? ui::Color{.red = 1, .green = 0.6F, .blue = 0.6F} : ui::Color{.red = 0.7F};
}});
```

## Text fields

`TextField` edits one line. It is bound to a signal in both directions: what the user types sets it, and setting it
changes what is shown. Input methods compose in the field itself.

```cpp
const ui::Signal<std::string> password{std::string()};
ui::TextField({.value = name, .placeholder = "Your name"});
ui::TextField({.value = password, .password = true, .on_submit = [password] { password.set(""); }});
```

What is selected with the pointer, Shift and the arrow keys, or Ctrl+A can be pasted with the middle button, here and in
other apps, where the desktop has that. What Tab selects, and a password, cannot.

A field has a menu with Undo, Redo, Cut, Copy, Paste and Select all, opened like any [context menu](#context-menus). An
app in another language gives its labels in `AppOptions::text_menu`:

```cpp
ui::App::Create({.id = "dev.example.notes",
                 .text_menu = {.undo = "Hoàn tác", .redo = "Làm lại", .cut = "Cắt",
                               .copy = "Sao chép", .paste = "Dán", .select_all = "Chọn tất cả"}});
```

A `FocusHandle` gives a field the focus from a handler, and selects its text:

```cpp
const ui::FocusHandle search;
ui::TextField({.value = query, .focus = search});
ui::Button({.label = "Find", .on_click = [search] { search.Focus(); }});
```

A search field can have an `.icon` before the text, and a `.hint` at its right end, such as the key that leads to it. The
hint is only shown while the field is empty and has no focus.

`demo/form.cpp` is a whole form with a placeholder, a password, a field that is enabled by another, and a submit with
Enter.

`TextArea` is the same for several lines, such as a message or notes. It wraps long lines, is `rows` lines high
unless the layout gives it more, as `Grow` does in a `Column`, and scrolls inside that.

```cpp
const ui::Signal<std::string> message{std::string()};
ui::TextArea({.value = message, .placeholder = "Your message", .rows = 8});
ui::Grow(ui::TextArea({.value = message}));
```

Both have `.frame = false` to drop the background, border, focus ring and padding, for a field that lines up with labels
or sits in a `Box` of the app's own:

```cpp
ui::Row({.gap = 8}, ui::Text("Subject:"), ui::Grow(ui::TextField({.value = subject, .frame = false})));
```

Enter starts a new line, so a form is submitted by a button or a shortcut: Ctrl+Enter is left to what is around the
area. Tab moves the focus, and does not select the text as it does in a field.
With `.tab_indents = true`, for notes or code, Tab and Shift+Tab indent the line or the selected lines by 4 spaces and
back, and Ctrl+Tab and Ctrl+Shift+Tab move the focus.

## Shortcuts

A window has shortcuts, for the keys that nothing in it uses itself. So `/` below goes to the search field, also from a
list in which no text starts with it, and is a letter like any other once the field has the focus:

```cpp
app->OpenWindow({.title = "Notes",
                 .shortcuts = {{.keys = {.key = "/"}, .on_press = [search] { search.Focus(); }},
                               {.keys = {.control = true, .key = "n"}, .on_press = AddNote}}},
                build);
```

The key is the character it types, "F1" to "F12", or "Enter". As Enter starts a new line in a `TextArea`, Ctrl+Enter
is the usual way to send what was written there. A [dialog](#dialogs) has shortcuts of its own.

`ShortcutField` shows a key combination and records another one after a click. It does not act on it: that is up to the
app.

```cpp
const ui::Signal<std::optional<ui::Shortcut>> open{ui::Shortcut{.control = true, .key = "k"}};
ui::ShortcutField({.value = open, .prompt = "Press the keys"});
```

## Layout

`Text` wraps at the width it gets. With `.max_lines` it shows at most that many lines, and text that needs more ends
the last one with an ellipsis:

```cpp
ui::Text(file.path, {.max_lines = 1});
```

`Column` places its children below each other, `Row` beside each other. Both take `gap`, `padding`, `align` (across:
start, center, end, stretch) and `justify` (along: start, center, end). `Grow(element, factor)` lets a child take the
space that its siblings leave. All lengths are logical pixels.

In a `Row` that is too narrow, text, text fields, `Select`s, sliders, progress bars, images and lists become narrower,
so that buttons keep their size: a text down to its longest word, or to the ellipsis if it has `max_lines`. A `Column`
shrinks nothing.

```cpp
ui::Row({.gap = 8},
        ui::Text("Name"),
        ui::Grow(ui::Text("takes the rest")));
```

`Box` gives one child a background, a border, space around it or a fixed size, and `Separator` is a line across a
`Column`. Together they make a card:

```cpp
ui::Box({.fill = ui::ThemeColor::kCard, .border = ui::ThemeColor::kBorder, .radius = 10},
        ui::Column({},
                   ui::Box({.padding = ui::Insets::All(12)}, ui::Text("First")),
                   ui::Separator(),
                   ui::Box({.padding = ui::Insets::All(12)}, ui::Text("Second"))));
```

The border is 1 wide, or as wide as `.border_width` says. It is drawn inside the box and takes no room, so a wide one
needs at least as much padding.

A fixed width lines up the columns of a table, and makes a control narrower than it is by itself:

```cpp
ui::Box({.width = 90}, ui::TextField({.value = delay}))
```

`Scroll(child)` shows content that may be higher than the space for it. It takes the wheel, touchpads, after which it
goes on for a moment, and, while the focus is in it, the arrow, Page Up, Page Down, Home and End keys, and keeps the
widget that Tab moves to in view. In a `Column`, wrap it in `Grow`, so that it gets the height that is left and not that
of its content:

```cpp
ui::Column({},
           ui::Text("Files", {.size = 24}),
           ui::Grow(ui::Scroll(ui::Column({.gap = 4, .padding = 8}, ui::Text("a"), ui::Text("b")))));
```

While the content does not fit, the indicator at the right edge can be dragged, and a press beside it scrolls by a
page. This does not move the focus, so a text field keeps it. The strip that takes the pointer for this is 12 pixels
wide, over the content: leave that much room at the right for what is to be clicked. The same goes for a `ListView`.
Both have an option `scrollbar`, a property like any other. With `kAuto` the indicator is there while the focus is in
the view, the pointer is over it or it scrolls, and fades away a second later; with `kHidden` it never is. The strip
then belongs to the content:

```cpp
ui::Scroll(std::move(content), {.scrollbar = ui::ScrollbarMode::kAuto})
```

With `horizontal` a `Scroll` moves to the side too, for what cannot be made narrower, such as a table or lines that must
not wrap. The content gets the width it wants, but at least that of the `Scroll`. A touchpad, the wheel with Shift, a
second indicator at the bottom, and Left and Right move it:

```cpp
ui::Scroll(ui::Text(log), {.horizontal = true})
```

`scrollbar_color` is its color, a translucent gray without it: a `ThemeColor`, or a `Color`, whose `alpha` lets the
content under it through.

An `Element` owns its widget: it can be moved, not copied, and is in one place only.

`ListView` shows a list that may be very long, because only the rows in view exist. Its items, key and builder are those
of a `For`, see below. It scrolls by itself, and the user can select a row if it is given a signal for the key of that
row:

```cpp
const ui::Signal<std::optional<int>> selected{std::nullopt};
ui::Grow(ui::ListView(files, [](const File& file) { return file.id; },
                      [](ui::Signal<File> file) {
                        return ui::Text([file] { return file.get().name; });
                      },
                      {.selected = selected,
                       .on_activate = [](int id) { OpenFile(id); },
                       .text = [](const File& file) { return file.name; }}));
```

A row is destroyed when it leaves the view, so what it must remember belongs in a signal of the app.

For headings between groups of rows, make them items too and say with `.selectable` which rows can be selected. A click
does not select the others, and the keys pass over them:

```cpp
.selectable = [](const Entry& entry) { return !entry.heading; }
```

For a list of pages beside the content, `.row_style = ui::RowStyle::kSidebar` marks the selected row with round corners
and a bar, and `ui::RowStyle::kRounded` with the corners alone. Put the list in a `Box` with the fill
`ui::ThemeColor::kSidebar`.

## Choosing files

`App::OpenFile` and `App::SaveFile` show the file dialog of the desktop and return at once. The result comes later: a
path, nothing if the user cancelled, or an error if the desktop has no file dialogs. Read and write the file in a job of
`Spawn`, so that a slow disk does not hold up the window:

```cpp
app.SaveFile({.title = "Export settings", .name = "settings.json"}, [&app](const ui::FileResult& file) {
  if (!file) {
    std::cerr << file.error().message << '\n';
  } else if (*file) {
    app.Spawn([path = **file] { return Write(path); }, [](bool written) { ... });
  }
});
```

`SaveFile` creates no file. It may name one that exists; the dialog has then usually asked whether to replace it.

## Dialogs

`Dialog` shows what its builder returns on a panel over the window while a signal is true. It takes no room where it
stands, so put it next to what opens it:

```cpp
const ui::Signal<bool> renaming{false};
ui::Column({},
           ui::Button({.label = "Rename", .on_click = [renaming] { renaming.set(true); }}),
           ui::Dialog({.open = renaming, .title = "Rename"}, [renaming, name] {
             return ui::Column(
               {.gap = 12}, ui::TextField({.value = name}),
               ui::Row({.justify = ui::Justify::kEnd},
                       ui::Button({.label = "Done", .on_click = [renaming] { renaming.set(false); }})));
           }));
```

`.padding` sets the space around the content. With 1, the content reaches the line around the panel, as for a settings
dialog with a sidebar, whose `Box` then follows the round corners with `.corners = ui::Corners{.top_left = 9,
.bottom_left = 9}`.

`.shortcuts` of a dialog work like those of a [window](#shortcuts) while it is on top, and those of the window rest:

```cpp
ui::Dialog({.open = writing,
            .shortcuts = {{.keys = {.control = true, .key = "Enter"}, .on_press = Send}}},
           [body] { return ui::TextArea({.value = body}); });
```

A dialog is modal: only it gets input, and Escape closes it. The content is built anew each time it opens, like that of
an `If`. The panel takes the width the content asks for, at least a minimum and at most the window less a margin, so a
`ListView`, or a `Row` with a growing child, makes it as wide as the window allows; `.justify` puts buttons at the end
without that. It does not scroll by itself: put content that may be higher than the window in a `Grow(Scroll(...))`.

## Context menus

`ContextMenu` puts a menu on a widget. A press of the secondary button opens it at the pointer, and the Menu key or
Shift+F10 at the focused widget, or at its caret or selected row. Its items are asked for each time, so they can fit the
state of the app:

```cpp
ui::ContextMenu(ui::Text(name), [name] {
  return std::vector<ui::MenuItem>{
    {.label = "Copy the name", .on_click = [name] { Remember(name.get()); }},
    {.label = "Clear",
     .on_click = [name] { name.set(""); },
     .disabled = name.get().empty(),
     .separator_before = true}};
});
```

For a menu on each row of a `ListView`, `builder` returns a `ContextMenu` around the row. A press then selects the row
and opens its menu, and the Menu key that of the selected row. One `ContextMenu` around the list serves the rows that
have none and the space below them.

A button that opens a menu below itself is a `MenuButton`. A click, Enter, Space or Down opens it:

```cpp
ui::MenuButton({.label = "Edit", .items = [name] {
  return std::vector<ui::MenuItem>{{.label = "Clear", .on_click = [name] { name.set(""); }}};
}})
```

## Tooltips

`Tooltip` shows a text once the pointer has rested on a widget for half a second, also on a disabled one:

```cpp
ui::Tooltip(ui::Button({.label = "Save", .disabled = unchanged}), "Write the file to disk")
```

The text can be a signal or a function; while it is empty nothing shows. The tooltip is drawn in the window, below the
widget or above it, and takes no input.

## Changing structure

Props change what a widget shows. To add and remove widgets, use `If` and `For`:

```cpp
const ui::Signal<std::vector<std::string>> names({"An", "Bình"});

ui::Column({.gap = 8},
           ui::If([names] { return names.get().empty(); }, [] { return ui::Text("Nobody yet"); }),
           ui::For(names, [](const std::string& name) { return name; },
                   [](ui::Signal<std::string> name) { return ui::Text(name); }));
```

`If` builds its content each time the condition becomes true and destroys it when it becomes false. `For` keeps one row
for each key: rows are built for new keys, destroyed with keys that are gone, and moved with the others, which keep
their state and the focus. A row reads its item through the signal it gets, which follows changes of the item. In a
`Column` or `Row` the content takes part in the layout as if it stood there itself.

### Rows that the user sorts

`Reorderable` is a `For` whose rows can be dragged to another place by the `DragHandle` in each. The others slide out of
the way. It does not change the list itself: `.on_move` does, or the row goes back.

```cpp
ui::Reorderable(
  names, [](const std::string& name) { return name; },
  [grip](ui::Signal<std::string> name) {
    return ui::Row({.align = ui::Align::kCenter}, ui::Grow(ui::Text(name)),
                   ui::DragHandle(ui::Box({.padding = ui::Insets::All(6)}, ui::Icon(grip))));
  },
  {.on_move = [names](std::size_t from, std::size_t to) {
     std::vector<std::string> list = names.Peek();
     ui::MoveItem(list, from, to);
     names.set(std::move(list));
   },
   .separators = true})
```

A row held at the top or bottom edge of a `Scroll` around the list scrolls it, faster the closer to the edge. Escape
gives a drag up. With the focus on a handle, Alt+Up and Alt+Down move its row.

## Windows

`App::OpenWindow` calls the builder at once, and may be called before `Run` and from handlers, tasks and effects. The
close button closes that window, and `Run` returns when the last one has closed, or after `Quit`. Open a window before
`Run`: without one it returns at once. A signal captured by the builders of two windows keeps both up to date.
`WindowOptions::min_size` keeps the user from making a window too small for its content.

## Background work

The UI thread must not wait for files, the network or long computations. `App::Spawn(work, done)` runs `work` on one of
a few worker threads and then `done` on the UI thread, with what `work` returned:

```cpp
const auto latest = std::make_shared<int>(0);
const auto search = [&app = *app, latest, matches](std::string query) {
  const int request = ++*latest;
  app.Spawn([query] { return Find(query); },
            [latest, request, matches](std::vector<std::string> found) {
              if (request == *latest) {
                matches.set(std::move(found));
              }
            });
};
```

`work` must not touch signals or the `App`: hand it copies of what it reads. `done` may use both. A job cannot be
cancelled, so an app that wants only the newest result counts its requests, as above. A job does not keep `Run` from
returning, but destroying the `App` waits for the jobs that are running, so long work needs a flag of its own that ends
it:

```cpp
const auto stop = std::make_shared<std::atomic<bool>>(false);
app->Spawn([stop] { Index(*stop); }, [] {});  // `Index` returns soon after the flag is set.
const int code = app->Run();
*stop = true;
return code;
```

## Threads

Everything belongs to the UI thread, which is the main thread. A thread of the app's own hands its results back with
`App::Post`, the only function that any thread may call:

```cpp
std::jthread worker([&app = *app, name] {
  std::string result = Load();
  app.Post([name, result] { name.set(result); });
});
```

The `App` must outlive such threads, so declare them after it. The thread must not be left with the last copy of a
signal.

## Errors

`App::Create` returns `std::expected<App, Error>`. What goes wrong later, such as a GPU driver that cannot start or a
lost connection, is told to `AppOptions::on_error`, which prints to stderr by default, and makes `Run` return
`EXIT_FAILURE`. A window that cannot be drawn is closed. mimikit uses no exceptions.

What is only missing from a window, such as the glyphs of a broken font or a picture too large for the GPU, is told to
`AppOptions::on_warning`, each message once. It prints to stderr by default and does not change what `Run` returns.
