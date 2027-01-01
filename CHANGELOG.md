# Changelog

## Unreleased

## 0.5.0

### Added

- `Video` shows frames that the app pushes into a `VideoStream` from any thread, such as those of a camera
- `VideoOptions::aspect_ratio` gives a `Video` the shape of its frames, as large as it fits
- `Fit::kOwnSize` shows a picture at its own size, times `ImageOptions::zoom`, and cuts off what is too large
- `WindowOptions::resizable` gives a window a fixed size, so that tiling compositors usually let it float
- `WindowOptions::fullscreen` shows a window on the whole screen, and follows what the desktop does
- `WindowOptions::maximized` does the same for a maximized window
- `TestWindow::fullscreen`, `SetFullscreen`, `maximized` and `SetMaximized` test that
- `WindowOptions::hide_idle_pointer` hides the pointer while it rests over a fullscreen window
- `SelectionAreaOptions::color` gives selected text a color of its own behind it
- `MenuItem::checked` shows a check mark, and `MenuItem::destructive` the color of errors
- `MenuButtonOptions::arrow` leaves out the arrow, such as for a button with only three dots
- `ButtonOptions::pressed` tells for how long a button is held
- `Fade` has a part fade in and out, such as controls over a `Video`
- `HoverAreaOptions::idle_after` tells when the pointer rests, to hide controls then
- `Slider(options, track)` is a slider on a track that the app draws, such as a timeline
- `SliderOptions::hovered` tells which value is under the pointer
- `SidePanelHandle` hides a `SidePanel` that floats, such as after a search in it
- `Checkbox(options, label)` takes any content as its label, such as a `RichText` that is struck out
- `HoldMouse`, `ReleaseMouse`, `MoveMouse`, `LeaveMouse`, `HoldKey` and `ReleaseKey` of `TestWindow` test what happens
  while something is held

### Fixed

- An animated image that takes longer to decode than it is shown stops, and no longer keeps a thread busy
- `HoverArea` sets `hovered` to false when the window closes under the pointer
- Selected text can be read on every `fill` of a `Box`, such as on white paper in the dark theme

## 0.4.0

### Breaking

- `Grow` makes a `Box` no larger than its `width` or `height` in the direction it grows

### Added

- `BoxOptions::min_width`, `max_width`, `min_height` and `max_height` limit the size of a `Box`
- The `width` and `height` of a `Box` can follow a signal
- `Percent` lets a widget take a part of the width of its `Column`, `Row`, `Wrap` or `Stack`
- `Column`, `Row` and `Stack` take a `std::vector<Element>` for children that are made at run time
- `Wrap` places its children beside each other and goes on in a new line, as words do in a text
- `Table` places its cells in rows and columns, with widths that are fixed, a percentage, a share or of the content
- `TableColumn::expand` widens a column of the content by what it holds, up to the width of the table
- `BoxOptions::borders` draws a line at some sides of a `Box`, each with its color and width
- `BoxOptions::shadow` draws a soft shadow around a `Box`
- `BoxOptions::clip` cuts the child of a `Box` off at its edges and round corners
- `BoxOptions::horizontal` and `vertical` place a child that is smaller than its `Box`
- `ImageOptions::width` and `height` give an `Image` a size that shrinks in a narrow place
- `ImageOptions::horizontal` and `vertical` place a picture whose shape is not that of its `Image`
- `ImageOptions::animated` keeps an animated image at its first frame
- A tooltip shows where a link in a `RichText` leads, and `RichTextOptions::link_tooltip` replaces its text
- `Link` makes a link of a picture or any other content
- `Toaster` shows short messages that go away by themselves, with a button such as "Undo", which
  `ToastHandle::Act` does for a key
- `Popover` shows any content beside a widget, such as a small form or the suggestions for a `TextField`
- `DialogOptions::on_close` can keep a `Dialog` open that the user closes
- `DialogOptions::close_on_press_outside` closes a `Dialog` by a press beside it
- `App::PostAfter` runs a task after a delay, and its `Timer` cancels it
- `<mimikit/testing.hpp>` runs the windows of an app in its tests: it clicks, types, finds widgets by name and moves the
  clock
- `WindowHandle::ClearFocus` takes the focus from the widget that has it, so that keys go to the window
- `DropArea` takes files that the user drags from another app
- `Show` hides a widget and keeps its state, unlike `If`
- `FirstThatFits` shows the first of its children that has room, such as buttons with or without labels
- `Split` lets the user resize two parts of a window by the line between them
- `SidePanelOptions::resize` lets the user resize a `SidePanel`
- `RowStyle::kPale` marks the selected row of a `ListView` with a pale color only
- `ListHandle` and `ScrollHandle` tell and set how far a `ListView` and a `Scroll` are scrolled
- `SwipeAction::full_swipe` can keep a swipe from running an action, and `SwipeOptions::by_pointer` leaves swiping to the
  touchpad
- `App::OpenPath` shows a file in the app that the user has for it
- `WindowHandle::Activate` brings a window to the front, such as after a click on a notification
- `WindowHandle::active` tells whether the user is in a window
- `WindowOptions::parent` keeps a window above the one it belongs to
- `App::SetClipboard` copies a text, such as for a button
- `App::reduced_motion` tells whether the user asked for less motion
- `AppOptions::sidebar_text` chooses the color of the text on `ThemeColor::kSidebar`, and what else lies there goes with
  it
- `AppOptions::secondary_text`, `error`, `card`, `border`, `hovered_row` and `selected_row` choose single colors
- `AppOptions::zoom` shows everything in the windows larger or smaller, also while they are open
- `AppOptions::quit_with_last_window` can keep `App::Run` going without a window
- `Shortcuts` gives keys a meaning in a part of a window
- `WindowShortcut::disabled` turns a shortcut off, and `repeats` runs it again while its keys are held
- "Escape" can be the key of a `Shortcut`
- `on_click` of a `Button` and a `Clickable` can take a `Click`, which tells whether Shift or Ctrl was held
- `ClickableOptions::selected` marks a `Clickable` as chosen
- `selected_fill`, `hover_fill` and `radius` set the background of a `Clickable`
- `HoverArea` tells the app whether the pointer is over something
- `TextFieldOptions::shortcuts` gives keys another meaning in a `TextField`, also Tab
- `TextFieldOptions::selection` and `TextAreaOptions::selection` are where the caret is, for the app to read and set
- `TextFieldOptions::on_paste` lets the app change what is pasted
- `size`, `weight` and `family` set the font of a `TextField` and a `TextArea`
- `FocusHandle::focused` tells whether the widget has the focus
- A `ShortcutField` records Tab with Ctrl, Alt or Super
- `TextOptions::line_height` sets how high the lines of a `Text` are
- `TextOptions::wrap` keeps a `Text` from breaking inside of words, or anywhere
- `TextOptions::family` and `TextPart::family` take a list, such as "Georgia, serif"
- `TextOptions::direction` sets which way the paragraphs of a `Text` read
- `TextOptions::indent` moves the start of the first line of a `Text`
- `RichText` shows a text whose parts differ in font, size, color, background or lines, and with links
- `SelectionArea` lets the user select over several `Text` and `RichText`
- `ThemeColor::kLink` is the color for the text of a link
- `TextMenuLabels::copy_link` is the label of the menu item that copies a link
- `ShortcutFieldOptions::on_missing_modifier` tells the app about a key that was pressed without Ctrl, Alt or Super
- `SidePanelOptions::bounce` turns off the bounce of a `SidePanel` that slides in
- `TextOptions::italic` shows a `Text` in the italic of its font
- SVG markers are drawn again, such as the arrowheads of a diagram
- The `paint-order` of an SVG is followed
- CSS in an SVG knows the selectors `[name]`, `[name=value]`, `+`, `~`, `:root`, `:first-child` and `:last-child`

### Fixed

- An invalid value in the CSS of an SVG no longer hides a valid attribute, and `initial` and `unset` are understood
- A `transform` on the root `<svg>` was ignored
- A `<switch>` in an SVG drew all it holds, not only the first that fits
- An element of an SVG was drawn although its `systemLanguage` or `requiredExtensions` say not to
- `WindowOptions::on_close`, the actions of a `Swipeable` and a list around a field ran before the word that an input
  method was composing was in the `value` of the field

### Improved

- A window with many large still images needs less memory: it decodes those far out of view again when they come back
- The browser can come to the front when `App::OpenUrl` opens a link
- A `SidePanel` bounces lightly as it slides in over the content
- A `SidePanel` hides sooner after the pointer left it

## 0.3.0

### Breaking

- The content of a `Scroll` is at least as high as the view, so that `Grow` works in it. Put a child that is
  not to fill the view, such as an `Image`, a `Clickable` or a `Box` with a `fill`, into a `Column`
- `frame` of a `TextField` and a `TextArea` is a `FieldFrame`: use `FieldFrame::kNone` instead of `false`
- SVG markers are no longer drawn, nor CSS rules with selectors other than by element, class and id. Convert markers to
  paths
- An SVG is refused if it nests or repeats so much that it takes several seconds or hundreds of MB to draw

### Added

- `AppOptions::text` and `AppOptions::sidebar` choose the colors of the text and of `ThemeColor::kSidebar`
- `ChoiceGrid` lets the user choose one of several pictures or other contents
- `Stack` places its children on top of each other
- `SidePanel` docks a panel at any side of the content, or slides it in over that while the pointer is at the edge
- `SliderOptions::marks` shows a dot on the track at each step
- `ShortcutFieldOptions::accept` refuses a shortcut, such as one that is taken
- `TextFieldOptions::digits_only` takes only the digits 0 to 9
- `invalid` of a `TextField` and a `TextArea` marks a text that is wrong, and `ThemeColor::kError` is the color for the
  message beside it
- `FieldFrame::kOnFocus` shows the border of a `TextField` or a `TextArea` only while it has the focus or is `invalid`
- `TextOptions::align` centers the lines of a `Text` or puts them at the end
- `WindowOptions::on_close` can keep a window open that the user closes, and `WindowOptions::open` closes it
- `App::OpenUrl` opens a link in the browser or the mail app
- The dashes of an SVG shape are in the units of its `pathLength`
- `ShortcutLabel` gives the text of a `Shortcut`, such as "Ctrl + K"

### Fixed

- A style sheet of an SVG for another medium, such as print, is no longer applied
- Some ordinary SVGs with an arc that ends where it starts took all memory and kept the app from ending
- A crafted SVG could crash the app, take all memory or keep a worker busy for ever
- Some SVGs were drawn wrong or in part: with `currentColor` and a `color` on the same element, numbers such as `5.` in
  a path, names such as `svg:path`, strokes that are scaled unevenly, or dashed circles
- Vietnamese letters typed with their marks apart could come from another font than the rest of the word
- `FocusHandle::Focus` did nothing for a field that the same handler made appear
- Another process on the session bus could answer a file dialog or change the color scheme
- The color scheme and the choice for less motion were not read from a desktop portal that started late or restarted
- A screen reader did not see the app if the accessibility registry started after the app asked for it
- An app had no input after the compositor replaced its seat
- A text field that was changed in response to closing a window or a popup could reach the input method late
- Scrolling over a window that was closed could be added to the next scroll
- A paste gave the text of a copy that the compositor had refused, rather than the clipboard
- The app could crash after a `Dialog` with a swiped `Swipeable` in it went together with the widgets around it
- The app could crash when rows of a `For` or a `ListView` went together, one with the focus and one with an open
  `Dialog`
- A paste by assistive technology could land in the wrong place in a field that was composing text
- Undo in a text field could take back the last edit together with a text that the app set after the field had
  lost the focus
- A window closed when there was no video memory to grow the glyph atlas
- The textures of the pictures of a closed window were not freed until another window drew
- The Menu key crashed the app on a `ListView` whose selected row has no height
- A `ListView` whose rows have no height, such as images without a `size`, made all of them and opened at the end
- `Segmented` marked the wrong item after a scroll under a resting pointer
- A `Select` without items opened an empty popup
- A `Swipeable` that was open while it had no width came back open to the other side

### Improved

- mimikit draws SVGs itself, which is faster for icons, and no longer depends on lunasvg
- With Vulkan, an idle app no longer keeps a second copy of its last large pictures in memory

## 0.2.0

### Breaking

- A selected `Button` and the selected rows of a `ListView`, a `Select` and a menu have the accent color, and text without
  a color of its own changes along. In such a row, give the text on a `Box` with a `Color` a `Color` too.
  `RowStyle::kSidebar` stays pale
- OpenGL ES 3.0 draws the windows by default, and Vulkan only where OpenGL does not run on the GPU. Set
  `AppOptions::renderer` to `RendererKind::kVulkan` to keep Vulkan
- Building mimikit also needs `egl`, `glesv2` and `wayland-egl`
- The indicator of a scrollbar takes the pointer up to 24 pixels from the edge instead of 12, which makes it easier to
  grab. Leave that much room beside what is to be clicked

### Added

- `AppOptions::renderer` and the environment variable `MIMIKIT_RENDERER` (`vulkan` or `opengl`) choose the renderer
- `ListView` highlights the row under the pointer, if the user can select it
- mimikit draws a title bar where the compositor does not, such as on GNOME, and `AppOptions::title_bar` names its
  buttons

### Fixed

- A window stayed large after being maximized or fullscreen, if the compositor left the size to it
- The fill of a selected row showed between the actions of a `Swipeable` in it
- Vulkan could choose a GPU that cannot show windows on the compositor

### Improved

- Placeholders, labels on the accent color, and secondary text on a selected row are easier to read
- The frames of fields, checkboxes and switches, and the scrollbars, stand out more
- A `TextArea` keeps its text beside the scrollbar

## 0.1.0

First release.
