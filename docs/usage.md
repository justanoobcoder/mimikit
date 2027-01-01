# Writing an app

Include `<mimikit/mimikit.hpp>` and link with the `mimikit` pkg-config module. C++23 is needed. This page shows how
things fit together; the headers, and the API reference made from them, document every option.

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
                      ui::TextField({.value = name, .placeholder = "Your name"}),
                      ui::Text([name] { return "Hello, " + name.get(); }),
                      ui::Button({.label = "Clear", .on_click = [name] { name.set(""); }}));
  });
  return app->Run();
}
```

The idea: **state lives in signals, and widgets follow them.** The tree is built once. A handler changes a signal, and
what shows that signal updates by itself.

The directory `demo` has a small app for most topics below, such as `demo/dialog` and `demo/list`. `demo/form` is a good
start, and `demo/themes` lets the user choose the colors.

## Signals

A `Signal<T>` holds a value. Copies share it, so lambdas capture it by value.

```cpp
const ui::Signal<int> count(0);
count.set(2);                               // Replaces the value.
count.Update([](int& value) { ++value; });  // Changes it in place.
count.get();                                // Reads and follows.
count.Peek();                               // Only reads.
```

| | |
|---|---|
| `Computed<T>` | A value derived from signals, computed again when they change |
| `Effect` | Runs at once, and again whenever something it read changes, until it is destroyed |
| `Batch` | Holds effects back until it ends. Handlers already run in one |
| `Untracked` | Reads without following |

A signal whose value holds its own handle is a reference cycle and leaks.

### Props

Most options are a `Prop<T>`, which takes a fixed value, a signal, a computed or a function:

```cpp
ui::Text("fixed");
ui::Text(name);
ui::Text([count] { return std::to_string(count.get()) + " files"; });
ui::Button({.label = "Clear", .disabled = [name] { return name.get().empty(); }});
```

`ui::Text(path, {.selectable = true})` lets the user select the text with the pointer, such as a path or an error
message, copy it with Ctrl+C or its context menu, and paste it elsewhere with the middle button. That menu comes
instead of that of a `ui::ContextMenu` around the text.

`ui::RichText` shows one text whose parts look different. What a part leaves open is as in the options of the whole:

```cpp
ui::RichText(std::vector<ui::TextPart>{{.text = "Delete "}, {.text = name.get(), .weight = 700}, {.text = "?"}},
             {.text = {.size = 16, .selectable = true}});
```

The vector can also come from a signal, a computed or a function.

A part with a `link` can be clicked, or reached with Tab and opened with Enter. The app decides what that does:

```cpp
ui::RichText(std::vector<ui::TextPart>{{.text = "Read "}, {.text = "the guide", .link = "https://example.org"}},
             {.on_link = [&app](const std::string& link) { app.OpenUrl(link); }});
```

Check a link that is from somebody else, as in a mail, before opening it: it can have any scheme, and its text can
name another address. A tooltip shows the link while the pointer rests on it. For such links, have it begin with what
matters most, as a long address can hide it:

```cpp
.link_tooltip = [](const std::string& link) {
  return std::vector<ui::TextPart>{{.text = HostOf(link) + "\n", .weight = 700}, {.text = link}};
}
```

The tooltip without this function writes line breaks and characters that do not show, or that turn the direction of the
text, as escapes such as `%0A`. What your function returns is shown as it is, so do the same there.

`ui::Link` makes a link of something else than words, such as a picture, and takes the same functions:

```cpp
ui::Link({.link = "https://example.org", .on_link = open}, ui::Image(banner, {.alt = "Example"}));
```

`ui::SelectionArea` gives all selectable texts in it one selection, as in a page with headings and paragraphs:

```cpp
ui::SelectionArea(ui::Column({.gap = 8}, ui::Text("Title", {.size = 20, .selectable = true}),
                             ui::RichText(paragraph, {.text = {.selectable = true}})));
```

What is selected has a tint of the accent behind it, which suits the `Box` that the text is in. For another color, give
`ui::SelectionArea({.color = yellow}, ...)`. Letters whose color is hard to read on it get another one while they are
selected.

## Layout

| | |
|---|---|
| `Column`, `Row` | Children below or beside each other, with `gap`, `padding`, `align` and `justify` |
| `Stack` | Children on top of each other, the last one uppermost, such as a button in the corner of a picture |
| `Grow(child)` | Takes the space that its siblings leave |
| `Percent(child, 50)` | Takes a part of the width of its `Column`, `Row`, `Wrap` or `Stack` |
| `FirstThatFits` | The first of its children that has room, such as a toolbar with labels or one without |
| `Wrap` | Children beside each other that go on in a new line, such as tags |
| `Table` | Cells in rows and columns, such as the labels and fields of a form |
| `Box` | One child with a background, a border, round corners, padding, or a fixed, smallest or largest size |
| `Separator`, `VerticalSeparator` | A line across a `Column`, one down a `Row` |
| `Scroll(child)` | Content that may be larger than its place |

```cpp
ui::Column({.gap = 8},
           ui::Row({.gap = 8}, ui::Grow(ui::Text(path, {.max_lines = 1})), ui::Button({.label = "Open"})),
           ui::Grow(ui::Scroll(std::move(content))));
```

- **In a `Column`, wrap a `Scroll`, a `ListView` or a `TextArea` that fills the rest in `Grow`.**
- A `Row` that is too narrow shrinks text, fields, sliders, lists and images, but not buttons. A `Column` shrinks
  nothing.
- `Text` wraps. With `max_lines` it ends with an ellipsis instead. `.align = ui::TextAlign::kCenter` centers its lines.
- `.wrap = ui::TextWrap::kWords` lets a long word run over the edge rather than break it, and `kNone` keeps each line
  whole. `.line_height = ui::LineHeight::Times(1.5F)` puts the lines further apart, and `.indent` moves the first one.
- The content of a `Scroll` is at least as high as the view. So for a page that ends in a list, put
  `ui::Scroll(ui::Column({}, ..., ui::Grow(list)))`: the list fills a high window, and in a low one the page scrolls.
  Put a child that is not to fill the view, such as an `Image` or a `Box` with a `fill`, into a `Column`.
- `Scroll` also goes to the side with `.horizontal = true`. `scrollbar` says when its scrollbar is shown. The scrollbar
  lies over the content, so leave 24 pixels at the right for what is to be clicked, or at the bottom.
- A page that is at most 720 wide, in the middle:
  `ui::Column({.align = ui::Align::kCenter}, ui::Percent(ui::Box({.max_width = 720}, page), 100))`.
- `Column`, `Row`, `Wrap` and `Stack` also take a `std::vector<Element>`, for children that are only known at run time,
  and `Table` a `std::vector<TableRow>`. For children that change later, use a `For`.
- Lengths are logical pixels.

A card with two parts:

```cpp
ui::Box({.fill = ui::ThemeColor::kCard, .border = ui::ThemeColor::kBorder, .radius = 10},
        ui::Column({},
                   ui::Box({.padding = ui::Insets::All(12)}, ui::Text("First")),
                   ui::Separator(),
                   ui::Box({.padding = ui::Insets::All(12)}, ui::Text("Second"))));
```

With `.clip = true` the `Box` cuts its child off at the round corners, such as rows with a color of their own or a
picture that go to its edges.

A form whose labels line up:

```cpp
ui::Table({.columns = {{}, {.grow = 1}}, .column_gap = 12, .row_gap = 8},
          ui::TableRow(ui::Text("Name"), ui::TextField({.value = name})),
          ui::TableRow(ui::Text("City"), ui::TextField({.value = city})),
          ui::TableRow(ui::TableCell(ui::Button({.label = "Save"}), 2)));  // Covers 2 columns.
```

A column is as wide as its content, unless it has a `width`, a `percent` or a `grow`. With `expand` it also takes a part
of what is left, by what it holds. A cell fills its place, so a `Box` in it can color all of it, and put its child in the
middle with `.vertical = ui::Align::kCenter`.

## Widgets

| Widget | For | Bound to |
|---|---|---|
| `Text` | Text | `Prop<std::string>` |
| `RichText` | A text whose parts differ in font, size or color | `Prop<std::vector<TextPart>>` |
| `Button`, `MenuButton` | An action, a menu | |
| `Clickable` | Any content that acts as a button | |
| `HoverArea` | Knowing whether the pointer is over something, and is moved | `Signal<bool>` |
| `DropArea` | Taking files that are dragged from another app | |
| `Link` | A picture or other content that is a link | `Prop<std::string>` |
| `Checkbox`, `Switch` | A choice for later, a setting that applies at once | `Signal<bool>` |
| `Slider` | A number in a range | `Signal<double>` |
| `Segmented`, `Select` | One of a few, one of many | `Signal<int>`, the place or -1 |
| `ChoiceGrid` | One of a few pictures or other contents | `Signal<int>`, the place or -1 |
| `TextField`, `TextArea` | One line, several lines | `Signal<std::string>` |
| `ShortcutField` | Recording a key combination | `Signal<std::optional<Shortcut>>` |
| `ProgressBar` | Progress from 0 to 1; `std::nullopt` if unknown | `Prop<std::optional<double>>` |
| `LoadingLine` | A `Separator` over which a streak runs while something loads | `Prop<bool>` |
| `Image`, `Icon` | A picture, a small shape in the color of the text | `Prop<ImageSource>` |
| `Video` | Live frames the app pushes, such as from a camera | `VideoStream` |

Widgets that are bound to a signal work both ways: the user changes it, and setting it changes what is shown.

```cpp
ui::Switch({.on = wifi, .label = "Wi-Fi"});
ui::Slider({.value = volume, .max = 100, .step = 1});
ui::Select({.items = std::vector<std::string>{"Small", "Large"}, .selected = size});
```

A `Checkbox` with `mixed` shows a dash, for one that stands for several others of which only some are checked.
Its label can also be any content, such as a `RichText` that is struck out while the box is checked:

```cpp
ui::Checkbox({.checked = done}, ui::RichText([done] {
  return std::vector<ui::TextPart>{{.text = "Buy milk", .strikethrough = done.get()}};
}));
```

A button can be `kPrimary`, for the most important one, or `kFlat`, for toolbars. `selected` marks the one of several
that is shown now.

### Text fields

```cpp
ui::TextField({.value = password, .password = true, .on_submit = LogIn});
ui::Grow(ui::TextArea({.value = notes, .placeholder = "Notes"}));
```

- Undo, copy and paste, a context menu and input methods are built in. `AppOptions::text_menu` translates the menu.
- `.frame = ui::FieldFrame::kOnFocus` shows the border only with the focus or `invalid`, for many fields in a table.
  Keep the default in a form, as a border is easier to see than the background alone.
- `.frame = ui::FieldFrame::kNone` removes the background, border and padding, to put a field into a `Box` of your own.
- Enter calls `on_submit` in a `TextField`, and starts a new line in a `TextArea`.
- `.digits_only = true` makes a `TextField` take only the digits 0 to 9, without an input method.
  The app checks the range.
- Tab moves the focus. `.tab_indents = true` lets it indent the text of a `TextArea`.

`invalid` gives a field a red frame. Say beside it what is wrong:

```cpp
ui::TextField({.value = port, .digits_only = true, .invalid = [port] { return !IsPort(port.get()); }});
ui::If([port] { return !IsPort(port.get()); },
       [] { return ui::Text("From 1 to 65535", {.color = ui::ThemeColor::kError}); });
```

A `FocusHandle` gives a field the focus:

```cpp
const ui::FocusHandle search;
ui::TextField({.value = query, .focus = search});
ui::Button({.label = "Find", .on_click = [search] { search.Focus(); }});
```

It also works for a field that the same handler only makes appear, as in a new row. `search.focused()` tells whether the
field has the focus.

A field that completes what is typed needs its caret and some of its keys. `selection` is bound to the caret, and
`shortcuts` come before the keys of the field, but not while an input method composes:

```cpp
ui::TextField({.value = to,
               .shortcuts = {{.keys = {.key = "Tab"}, .on_press = Accept, .disabled = no_list}},
               .selection = caret});
```

`Accept` sets `to` and `caret` in one `Batch`, or in a handler, which is one.

### Buttons that are held

`on_click` tells of a whole click. For what lasts as long as the button is held, such as rewinding, give it a signal and
follow that:

```cpp
const ui::Signal<bool> rewinding{false};
ui::Button({.label = "Rewind", .pressed = rewinding});
// Kept by the app for as long as the window:
const ui::Effect follow([rewinding, player] { player->SetRewinding(rewinding.get()); });
```

It is true for a press of the pointer and for Space. It becomes false whichever way that ends: also if the pointer is
dragged off the button or leaves the window, the button is disabled or removed, the window loses the focus or closes, or
a dialog or a menu opens, and before `App::Run` returns. Enter only clicks.

### Images

```cpp
const ui::ImageSource photo = ui::ImageSource::File("/usr/share/backgrounds/a.jpg");
ui::Image(photo, {.size = ui::Size{.width = 160, .height = 90}, .fit = ui::Fit::kCover, .alt = "A lake"});

const ui::ImageSource plus = ui::ImageSource::Bytes(
  R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16">
       <path d="M7 2h2v5h5v2H9v5H7V9H2V7h5z"/>
     </svg>)");
ui::Button({.label = "New", .icon = plus});
```

- PNG, JPEG, GIF, WebP and SVG are supported. Animations play by themselves while they are seen,
  unless `animated` is false, as a setting of your app may say.
- `size` is kept in any place. `width` and `height`, or one of them, shrink where there is less room.
- For a picture behind other widgets, put an `Image` with `.size = ui::Size{}` first in a `Stack`: it fills it.
  With `Fit::kOwnSize` it is not made to fit, as a background of CSS without a `background-size`.
- **Keep the `ImageSource`**: copies share the decoded image, while each call of `File` or `Bytes` decodes again.
- Give an image a `size`, so that nothing moves when it arrives.
- An `Icon` only uses the shape of the image, and works in light and dark. Prefer SVG, which is sharp at every scale.

### Video

A `Video` shows the frames that you push into a `VideoStream`. You decode them; mimikit has no codecs and plays no sound.

```cpp
const ui::VideoStream camera = ui::VideoStream::Create(*app);
app->OpenWindow({.title = "Camera"}, [camera] {
  return ui::Video(camera, {.fit = ui::Fit::kCover, .accessible_name = "Front door"});
});

// On the thread that decodes, for each frame:
camera.PushFrame(pixels, width, height, stride, ui::VideoFormat::kBgra8);
```

- `PushFrame` copies the pixels on the thread that calls it, and the UI thread only repaints. If frames come faster than
  the window draws, the latest one is shown.
- A frame never changes the layout. Without a `size` a video takes the room there is, so put it into a `Grow` in a
  `Column`.
- `.aspect_ratio = 16.0F / 9` has it keep the shape of the frames: it takes the largest size of that shape in the room
  there is. In a `Box` that centers it, that leaves no bars, and a caption beside it in a `Stack` lies on the picture.
  For one at each side, give the `Stack` two: a `Row` with a `Grow` in between would be as wide as the room.
- **End the threads that push before the `App` is destroyed**, for example by a `std::jthread` that is made after it.

### Timelines

A `Slider` can have a track of your own, which is as wide as its range. `hovered` has the value under the pointer:

```cpp
const ui::Signal<std::optional<double>> over{std::nullopt};
ui::Slider({.value = hour, .max = 24, .accessible_name = "Time of the day", .hovered = over},
           ui::Box({.fill = ui::ThemeColor::kCard, .height = 24}, Recordings()));
ui::Text([over] { return over.get() ? Clock(*over.get()) : std::string(); });
```

### Controls that hide

A `Fade` shows its child while a signal is true. While it is hidden, the pointer gets to what lies below it in a `Stack`.
A `HoverArea` with `idle_after` says when the pointer is used:

```cpp
const ui::Signal<bool> used{false};
ui::HoverArea({.hovered = used, .idle_after = std::chrono::seconds(3)},
              ui::Stack({.vertical = ui::Align::kEnd}, ui::Video(feed), ui::Fade(used, Controls())));
```

- `used` stays true while a button or a slider in the area is held, and while a menu or a dialog of it is open.
- For who uses the keyboard, show the controls after a key too, such as with a shortcut of the window. A `Fade` that
  hides takes the focus from what is in it.
- With 3 seconds, the controls hide together with the pointer of a fullscreen window that has `.hide_idle_pointer`.
- A `Fade` costs an extra image of the size of the window while it changes, and nothing before and after.

## Changing structure

`If` shows its content while a condition is true. `For` has a row for each item of a list:

```cpp
const ui::Signal<std::vector<std::string>> names({"An", "Bình"});

ui::Column({.gap = 8},
           ui::If([names] { return names.get().empty(); }, [] { return ui::Text("Nobody yet"); }),
           ui::For(names, [](const std::string& name) { return name; },
                   [](ui::Signal<std::string> name) { return ui::Text(name); }));
```

`If` destroys the content when it hides it. `Show(shown, child)` keeps it, with the text, the caret and the scroll position
in it. Use it to switch between a few views, and `If` for what is rarely seen. `Fade(shown, child)` does the same but
keeps the place of the child free, and has it fade in and out, see [Controls that hide](#controls-that-hide).

The second argument of `For` gives the key of an item. Rows with the same key stay when the list changes, and keep their
state and the focus. A row reads its item through the signal it gets.

### Long lists

A `ListView` takes the same arguments, but only the rows in view exist. The user can select a row:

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

- **A row is destroyed when it leaves the view.** Keep what it must remember in signals of the app.
- `on_activate` is called for a double click or Enter.
- With `text`, typing goes to the row that starts with it: "da n" finds "Đà Nẵng".
- `selectable` leaves out rows such as headings.
- `row_style` changes how the selected row and the one under the pointer look, such as `kSidebar` for a list of pages
  and `kPale` for one beside what it opens.

### Selecting several rows

Give `selection` instead of `selected`. It holds the keys of the selected rows:

```cpp
const ui::Signal<std::vector<int>> selection{std::vector<int>{}};
// In the options of the ListView: {.selection = selection}
```

| To | Pointer | Keys |
|---|---|---|
| Select one row | Click | Up, Down, Page Up, Page Down, Home, End, typing |
| Add or remove a row | Ctrl+click | Ctrl with a key above moves only, then Ctrl+Space |
| Select all from the last of those rows to here | Shift+click | Shift with a key above |
| Add such a range | Ctrl+Shift+click | Ctrl+Shift with a key above |
| Select all | | Ctrl+A |

The keys start from the current row, the last one clicked or moved to, which the focus ring goes around. Enter
activates it.

A context menu on a selected row keeps the selection, so its items can act on all of it. On another row it selects that
row first.

**A selected key stays when its item leaves the list**, such as when a filter hides it, so it shows as selected when the
item is back. Selecting anew, as by a plain click, drops such keys; what is done with Ctrl keeps them. So an action on
the whole selection must skip the keys that are not shown:

```cpp
const std::vector<int> selected = selection.Peek();
const std::unordered_set<int> keys(selected.begin(), selected.end());  // There may be many.
for (const File& file : shown.Peek()) {
  if (keys.contains(file.id)) {
    Delete(file);
  }
}
```

`demo/inbox` does this.

### Loading more items

`on_near_end` is called when the end of a `ListView` comes near, and for an empty one. Load the next page there:

```cpp
const ui::Signal<std::vector<File>> files({});
const ui::Signal<bool> loading{false};
const ui::Signal<bool> complete{false};

const auto load_more = [&app, files, loading, complete] {
  if (loading.Peek() || complete.Peek()) {
    return;
  }
  loading.set(true);
  app.Spawn([offset = files.Peek().size()] { return FetchPage(offset); },
            [files, loading, complete](std::vector<File> page) {
              loading.set(false);
              complete.set(page.empty());
              files.Update([&page](std::vector<File>& all) {
                all.insert(all.end(), page.begin(), page.end());
              });
            });
};
// In the options of the ListView: {.on_near_end = load_more}
```

- **Ignore the call while a page is loading, and after the last one**: it comes again when the user scrolls away and
  back.
- After a failure it also comes again only then, and never for a list too short to scroll away. Offer a button that
  calls `load_more` too.
- It does not come again for a page that leaves the same item last, such as one that a filter hides or that is sorted in
  above. Load the next page yourself then; a lambda cannot name itself, so make `load_more` a member function.
- To show that a page is loading, put an `If` with a text below the list.

### Where a list is

To come back to a list where the user left it, as after a visit to another folder, use a `ListHandle`. It goes by the key
of the row at the top, so items that came meanwhile do not matter:

```cpp
const ui::ListHandle<int> mails;  // In ListOptions::handle.
left[folder] = mails.position();
mails.Restore(left[next]);        // {} is the start. mails.Show(id) shows one row.
```

A `ScrollHandle` does the same for a `Scroll`, with a distance.

### Rows to sort by dragging

`Reorderable` is a `For` whose rows have a `DragHandle`. It does not change the list itself: `on_move` does.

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
   }})
```

With the focus on a handle, Alt+Up and Alt+Down move its row.

### Rows to swipe

`Swipeable` lets the user drag a row aside, with the pointer or two fingers on a touchpad, to reach actions beside it:

```cpp
ui::Swipeable({.leading = {{.label = "Done", .icon = check, .color = green, .on_action = [id] { Finish(id); }}},
               .trailing = {{.label = "Snooze", .icon = clock, .color = orange, .on_action = [id] { Snooze(id); }},
                            {.label = "Trash", .icon = trash, .color = red, .on_action = [id] { Delete(id); }}}},
              MailRow(mail))
```

- After a short way the row goes back; further, it stays open for a click on an action.
- **Over most of the width, letting go runs the outermost action**: here "Done" or "Trash". Let the user undo it.
  `.full_swipe = false` in an action prevents that, such as for one that cannot be undone.
- `.by_pointer = false` leaves swiping to the touchpad.
- **Offer the same actions for the keyboard**, such as in a `ContextMenu` around the `Swipeable`, not in it: the keys
  would not find the menu of a selected row there.
- **In a `ListView`, make the `Swipeable` the whole row**, with any padding inside of it. Only then does the fill of a
  selected row move along.

`demo/inbox` does all of this.

## Side panels

`Split` puts a line between two parts that the user can drag, such as a list and what is chosen in it. The app keeps the
size in a signal:

```cpp
const ui::Signal<float> list_width{450};

ui::Split({.size = list_width, .min = 300, .max = 720, .min_content = 420, .initial = 450}, MailList(), Reader());
```

- In a small window the panel gives way, without a change of the signal: that is what the user chose.
- To hide one of the parts, wrap it in a `Show`. The other one then has all the room.
- For three parts, make one `Split` the content of another.

`SidePanel` shows a panel, such as a sidebar, beside the content while a signal is true:

```cpp
const ui::Signal<bool> pinned{true};
ui::SidePanel({.pinned = pinned, .side = ui::PanelSide::kLeft},
              ui::Box({.padding = ui::Insets::All(12), .width = 220}, std::move(sidebar)),
              std::move(content))
```

- **While `pinned` is false, the panel is hidden.** It slides in over the content while the pointer is at that edge, or
  while the keyboard has the focus in it. Escape hides it then.
- A `SidePanelHandle`, given as `.handle`, hides it from code, also under the pointer: such as after a search in it.
- It bounces lightly as it slides in; `.bounce = false` turns that off.
- A button in the panel that changes `pinned` hides the panel and, while it floats, docks it again.
- Give the panel its width with a `Box`, or its height at the top and the bottom. Its color is the `fill` of the
  `SidePanel`, as its corners are round while it floats.
- `.resize = ui::PanelResize{.size = width, ...}` lets the user drag its line, as that of a `Split`.
- For several sides, make one `SidePanel` the content of another. The outer one gets the corners.

`demo/inbox` has one.

## Dialogs, popovers, menus, toasts and tooltips

A `Dialog` is shown while its signal is true. It takes no room where it stands, so put it beside what opens it:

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

It gets all input while it is open, and Escape closes it. `close_on_press_outside` has a press beside it do the same,
and `on_close` can refuse, as that of a window does, to ask about unsaved changes first. Put content that may be
higher than the window into a `Grow(Scroll(...))`.

A `Popover` shows more than a menu can hold beside a widget, which it wraps. It has all input as a `Dialog` does, and a
press beside it closes it:

```cpp
ui::Popover({.open = later}, ui::Button({.label = "Send later", .on_click = [later] { later.set(true); }}),
            [later] { return Times(later); })
```

With `takes_focus = false`, the focus stays in the widget, so the user can go on typing. That is for suggestions. The
keys that choose one are those of the `TextField`, and `disabled` gives them back to it while there are none:

```cpp
const std::function<bool()> closed = [open] { return !open.get(); };
ui::Popover(
  {.open = open, .align = ui::Align::kStretch, .takes_focus = false},
  ui::TextField({.value = to,
                 .shortcuts = {{.keys = {.key = "Down"}, .on_press = Next, .disabled = closed, .repeats = true},
                               {.keys = {.key = "Enter"}, .on_press = Take, .disabled = closed}}}),
  Suggestions)
```

A `ContextMenu` opens with the secondary button, the Menu key or Shift+F10. A `MenuButton` takes the same items:

```cpp
ui::ContextMenu(ui::Text(name), [name] {
  return std::vector<ui::MenuItem>{
    {.label = "Copy the name", .on_click = [name] { Remember(name.get()); }},
    {.label = "Clear", .on_click = [name] { name.set(""); }, .separator_before = true}};
});
```

`.shortcut = {{.control = true, .key = "c"}}` shows the keys beside the label. They only work if the window has that
shortcut too.

`.checked = loud.Peek()` puts a check mark before an item, for one that turns something on and off or is one of several.
As the items are asked for each time the menu opens, it is always up to date. `.destructive = true` shows an item in the
color of errors, for one that deletes something. A `MenuButton` with only an icon, such as three dots, looks best with
`.arrow = false`.

For a menu on each row of a `ListView`, return a `ContextMenu` from the builder of the row.

A `Toaster` around the content of a window shows what just happened, for a few seconds. Its `ToastHandle` shows a
message from anywhere:

```cpp
const ui::ToastHandle toasts;
ui::Toaster(toasts, Inbox(toasts));
// In a handler:
toasts.Show({.text = "Message deleted", .action = "Undo", .on_action = Restore});
```

`toasts.Act()` does what the button of the toast does, such as for a key that undoes as long as the toast is there.

A `Tooltip` appears when the pointer rests on a widget. Give one to each button that only has an icon:

```cpp
ui::Tooltip(ui::Button({.icon = plus, .on_click = New}), "New file")
```

## Accessibility

Screen readers and other assistive technology learn from each widget what it is and what state it is in. What is left to
you is a name where none can be found. A widget is called by the first of these that it has:

1. `accessible_name`, which is not shown
2. Its label, the text in it, or the `alt` of an `Image`
3. The placeholder of a text field
4. The text of the `Tooltip` on it, which else describes it

So give one to a button that only has an icon, and to a field or a slider whose label is a `Text` of its own:

```cpp
ui::Button({.icon = plus, .on_click = New, .accessible_name = "New file"});
ui::Row({.gap = 8}, ui::Text("Volume"), ui::Grow(ui::Slider({.value = volume, .accessible_name = "Volume"})));
```

- A `Dialog` is called by its title. One without needs an `accessible_name`.
- An `Icon` or an `Image` without a name is taken for decoration and left out.
- A `Select` with a name of its own has the chosen item as its description, and a `ShortcutField` its shortcut.
- The content of a password field is never told.

## Shortcuts

The shortcuts of a window get the keys that nothing in it uses, so `/` is still a letter in a text field:

```cpp
app->OpenWindow({.title = "Notes",
                 .shortcuts = {{.keys = {.key = "/"}, .on_press = [search] { search.Focus(); }},
                               {.keys = {.control = true, .key = "n"}, .on_press = AddNote}}},
                build);
```

The key is the character it types, "F1" to "F12", or the name of another one, such as "Enter", "Escape" or "PageUp":
see `Shortcut`. While `disabled` is true, the key does what it would do without the shortcut, and with `repeats` a held
key runs it again and again. A `Dialog` has `shortcuts` of its own; those of the window rest while it is open.

`Shortcuts` is for a part of a window, and works while the focus is in it. A key goes from the focused widget outwards,
through each `Shortcuts` around it, to the window. With `keep_plain_keys`, letters that nothing in the part uses do not
get that far:

```cpp
ui::Shortcuts({.shortcuts = {{.keys = {.key = "Escape"}, .on_press = Close}}, .keep_plain_keys = true}, card)
```

A `ShortcutField` lets the user choose one. `accept` refuses one that is taken, and `ShortcutLabel` gives its text:

```cpp
ui::ShortcutField({.value = open, .accept = [close, problem](const ui::Shortcut& keys) {
                     const bool taken = keys == close.Peek();
                     problem.set(taken ? ui::ShortcutLabel(keys) + " is taken" : "");
                     return !taken;
                   }, .on_missing_modifier = [problem] { problem.set("Needs Ctrl, Alt or Super"); }})
```

`on_missing_modifier` is called when the user presses a key such as K alone while the field records. F1 to F12 need no
modifier.

## Colors and motion

For a user who asked the desktop for less motion, widgets and the wheel jump instead of sliding. Only an app that moves
things of its own has to ask `App::reduced_motion`.

Widgets follow the light or dark scheme of the desktop. `AppOptions` can change this for the whole app:

| Option | |
|---|---|
| `color_scheme` | Forces light or dark; a signal makes it a setting |
| `accent` | The color of what is on, selected or focused, instead of blue |
| `background` | The color of the windows. Fields, buttons and cards follow it, the text does not |
| `sidebar` | The color of `ThemeColor::kSidebar`, instead of one that follows `background` |
| `text` | The color of the text. Secondary, disabled and placeholder text follow it |
| `sidebar_text` | The color of the text on a `Box` or `SidePanel` with the fill `ThemeColor::kSidebar`. All else there follows it, so a dark sidebar can be beside light content |
| `secondary_text`, `error`, `card`, `border`, `hovered_row`, `selected_row` | Single colors, instead of those that follow the ones above |

Take colors from the theme where you can, as they follow the scheme. For your own, ask `App::dark`:

```cpp
ui::Text("Saved a minute ago", {.color = ui::ThemeColor::kSecondaryText});
ui::Text("warning", {.color = [dark = app->dark()] {
  return dark.get() ? ui::Color{.red = 1, .green = 0.6F, .blue = 0.6F} : ui::Color{.red = 0.7F};
}});
```

To let the user choose between sets of colors, give each option a function that reads the chosen set. mimikit has no
sets of its own. `demo/themes` is a page for this to copy, with pictures of the sets: put your colors in it.

```cpp
const ui::Signal<Palette> palette{kPaper};
auto app = ui::App::Create({.accent = [palette] { return palette.get().accent; },
                            .background = [palette] { return palette.get().background; },
                            .sidebar = [palette] { return palette.get().sidebar; },
                            .text = [palette] { return palette.get().text; },
                            .sidebar_text = [palette] { return palette.get().sidebar_text; }});
```

In a selected row of a `ListView`, which has the accent color unless its `row_style` is a pale one, each `ThemeColor`
becomes one that is readable there. A `Color` stays what it is, so check yours on the accent too. Text on a `Box` that
you `fill` with a `Color` needs one of its own, as the text of the theme changes there.

A `Button` can have colors of its own. Give it a `fill`, and it finds the shades for the pointer and a press, and black or
white for the label. With `ThemeColor::kAccent` it looks like a primary button. `color` chooses the color of the label
instead; whether it is readable is then up to you:

```cpp
const ui::Color red{.red = 0.8F, .green = 0.2F, .blue = 0.2F};
ui::Button({.label = "Delete", .on_click = Delete, .fill = red});
ui::Button({.label = "Delete", .on_click = Delete, .kind = ui::ButtonKind::kFlat, .color = red});
```

## Windows

`OpenWindow` works before `Run` and from handlers. `Run` returns when the last window has closed, or after `Quit`. Open
a window before `Run`, or it returns at once. `WindowOptions::min_size` keeps a window from getting too small.

`AppOptions::zoom` shows everything larger or smaller, for a setting such as "Interface size". A signal or a function is
followed while the windows are open, and what the app gives, such as the width of a `Box`, stays as it is.
`demo/inbox` has shortcuts for it.

With `AppOptions::quit_with_last_window` set to false, `Run` goes on until `Quit`, such as to finish sending after the
window has closed:

```cpp
const ui::Effect quit([&app, open, sending] {
  if (!open.get() && sending.get() == 0) {
    app.Quit();
  }
});
```

Where the compositor draws no title bar, such as on GNOME, mimikit draws one. `AppOptions::title_bar` translates the
names of its buttons.

`WindowOptions::title` is a `Prop`, so it can change while the window is open:

```cpp
app->OpenWindow({.title = [name, dirty] { return (dirty.get() ? "*" : "") + name.get(); }}, build);
```

`on_close` can keep a window open that the user closes, such as to ask about unsaved changes. Setting `open` to false
closes it without asking:

```cpp
app->OpenWindow({.open = open, .on_close = [dirty, asking] {
                   asking.set(dirty.Peek());
                   return !dirty.Peek();
                 }},
                build);
// In `build`:
ui::Dialog({.open = asking, .title = "Discard the changes?"}, [open, asking] {
  return ui::Row({.gap = 8},
                 ui::Button({.label = "Keep editing", .on_click = [asking] { asking.set(false); }}),
                 ui::Button({.label = "Discard", .on_click = [open] { open.set(false); }}));
});
```

A tiling compositor makes every window as large as its tile, whatever `size` says, and an app cannot ask to float. It
usually lets two kinds of window float: one with a `parent`, and one that is not `resizable`. Use the latter only for a
window whose content never needs more room, such as a calculator. For any other window the user can write a rule in the
settings of the compositor, which finds it by `AppOptions::id`.

```cpp
app->OpenWindow({.title = "Calculator", .size = {320, 480}, .resizable = false}, build);
```

`fullscreen` is a signal that shows the window on the whole screen, such as for a video:

```cpp
const ui::Signal<bool> full(false);
const auto leave = [full] { full.set(false); };
app->OpenWindow({.shortcuts = {{.keys = {.key = "F11"}, .on_press = [full] { full.set(!full.Peek()); }},
                               {.keys = {.key = "Escape"}, .on_press = leave}},
                 .fullscreen = full},
                build);
```

The desktop decides, and may also start or end it by a key binding of its own. The signal follows, so let the content
depend on it and not on the key. With `.hide_idle_pointer = true` the pointer disappears after it has rested for 3
seconds over the fullscreen window, until it is used again.

`maximized` is a signal of the same kind, which also follows the title bar. An app that saves it can open its window as
it was left:

```cpp
const ui::Signal<bool> maximized(saved.maximized);
app->OpenWindow({.maximized = maximized}, build);
```

`size` is then what the window gets once it is restored. Some compositors ignore the request while a window opens, and
the signal becomes false.

A `WindowHandle` names a window for what comes later. `handle.active()` tells whether the user is in it, and `parent`
keeps a window above another one, such as that of a message being written:

```cpp
const ui::WindowHandle main;
app->OpenWindow({.title = "Mail", .handle = main}, build);
// In a handler:
app->OpenWindow({.title = "New message", .parent = main}, build_message);
```

`main.Activate(token)` brings a window to the front, such as after a click on a notification, which sends the token with
it. Without a token it works right after the user did something in another window of the app. Otherwise the desktop may
only mark the window. mimikit takes the token that a launcher passes to a new app by itself.

`main.ClearFocus()` takes the keyboard focus from the widget that has it. Call it in a shortcut that moves through a
list or a picture without giving it the focus: a button that was clicked before would otherwise take the Enter that
comes next.

## Separating logic from widgets

A signal needs no window and no `App`, so the state and the rules of an app can be a type of their own, which includes
only `<mimikit/signal.hpp>`. The widgets follow its signals and call its functions:

```cpp
struct TodoModel {
  ui::Signal<std::vector<Task>> tasks{std::vector<Task>{}};
  ui::Signal<std::string> draft{std::string()};
  ui::Computed<bool> can_add{[draft = draft] { return !draft.get().empty(); }};

  void Add() const;  // Makes a task of the draft.
};

ui::Element AddButton(const TodoModel& model) {
  return ui::Button({.label = "Add",
                     .on_click = [model] { model.Add(); },
                     .disabled = [model] { return !model.can_add.get(); }});
}
```

- **Capture such a model by value.** Copies share its signals. Its functions are `const`, as a handler can only call
  those on what it captured, and they change what the signals hold and not the model. In a `Computed` of
  the model, capture the signals and not `this`, as the model that it points to may be gone.
- A model that also owns something else, such as a database, is not to be copied: hold it in a `std::shared_ptr`, or
  have it outlive the `App`.
- The model belongs to the UI thread, as its signals do. Slow work goes in functions that take and return plain values,
  see [Background work](#background-work).

The demo `todo` is a whole app like this: `demo/todo/todo_model.cpp` has the logic, `demo/todo/todo_view.cpp` the
widgets, and `tests/todo_test.cpp` tests both.

## Background work

The UI thread must not wait for files, the network or long computations. `Spawn` runs `work` on another thread, and then
`done` on the UI thread with its result:

```cpp
app.Spawn([path] { return Read(path); },
          [content](std::string text) { content.set(std::move(text)); });
```

- **`work` must not touch signals or the `App`.** Give it copies of what it needs. `done` may use both.
- The few workers also decode images, so long jobs can make images show late.
- A job cannot be cancelled. If only the newest result matters, count the requests and ignore old ones in `done`.
- Destroying the `App` waits for running jobs, so give a long one a flag that ends it.

A thread of your own hands its results back with `App::Post`, the only function that other threads may call. The `App`
must outlive that thread.

`App::PostAfter` runs a task on the UI thread after a delay. The `Timer` that it returns can cancel it until then:

```cpp
opened = app.PostAfter(std::chrono::seconds(2), [seen] { seen.set(true); });
// When the user moves on before that:
opened.Cancel();
```

### Copying

Text fields and selected texts copy by themselves. `app.SetClipboard(text)` does it for a button such as "Copy all".
Call it from the handler, as the compositor may refuse a copy without input from the user.

### Choosing files

`OpenFile` and `SaveFile` show the file dialog of the desktop and return at once. The result comes later: a path,
nothing if the user cancelled, or an error.

```cpp
app.SaveFile({.title = "Export settings", .name = "settings.json"}, [&app](const ui::FileResult& file) {
  if (!file) {
    std::cerr << file.error().message << '\n';
  } else if (*file) {
    app.Spawn([path = **file] { return Write(path); }, [](bool written) { ... });
  }
});
```

`SaveFile` only gives a path and writes nothing. `OpenFiles` lets the user choose several files and gives a list of
paths, which is empty if the user cancelled. `OpenDirectory` gives the path of a directory, and an error on desktops that
are too old for that.

All can start in a `directory`, and those for files can show only some types:

```cpp
app.OpenFile({.title = "Import",
              .directory = home + "/Documents",
              .filters = {{.name = "Settings", .patterns = {"*.json"}}, {.name = "All files", .patterns = {"*"}}}},
             ...);
```

Bind `filter` to a `Signal<int>` to choose the first type that is shown and to learn which one the user picked, such as
for the extension of a new file.

The system may ignore these options, and the user may choose another type of file, so check what you get.

To take files that the user drags from another app, put a `DropArea` around the place for them. It shows a frame while
files are over it, and `on_drop` gets their paths. Keep a button that calls `OpenFiles`, for those who use the keyboard:

```cpp
ui::DropArea({.on_drop = [attach](const std::vector<std::string>& paths) { attach(paths); }}, Message());
```

### Opening links

`app.OpenUrl("https://example.org")` opens a link in the browser. It returns at once, and a failure is a warning, see
[Errors](#errors), unless you give it a function to tell. `app.OpenPath(path)` does the same for a file, such as an
attachment that was saved.

## Errors

mimikit uses no exceptions. `App::Create` returns `std::expected`. Later errors go to `AppOptions::on_error` and make
`Run` return `EXIT_FAILURE`. Small ones, such as a glyph that cannot be drawn, go to `on_warning`. Both print to stderr
by default.

## Renderer

mimikit draws with OpenGL, or with Vulkan where OpenGL does not run on the GPU. The app or its user can choose one:

```cpp
auto app = ui::App::Create({.id = "dev.example.hello", .renderer = ui::RendererKind::kVulkan});
```

```sh
MIMIKIT_RENDERER=opengl ./app      # or vulkan; it overrides the choice of the app
```

If the chosen one does not start, the other one is used and `on_warning` is told.

## Tests

`<mimikit/testing.hpp>` clicks and types in the windows of an app without a window system: see
[Testing an app](testing-apps.md).

## Faster builds

Precompile a header that includes `<mimikit/mimikit.hpp>`, such as with Meson's `cpp_pch`, and split a large app into
several files.
