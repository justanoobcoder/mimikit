# Architecture

How the code works: the big picture, and the rules that are easy to break. Details are in the comments of the code, next
to what they describe. Why things are built this way is in [design.md](design.md).

## Overview

```
        UI thread (main)                             Render thread
 ┌─────────────────────────────┐              ┌───────────────────────┐
 │ events -> widgets, signals  │    Frame     │ Frame -> GPU          │
 │ layout, text shaping        │ ───────────> │ glyph atlas, textures │
 │ paint into a Frame          │ <─────────── │ present               │
 └─────────────────────────────┘ Post: errors └───────────────────────┘
        │                ▲
        │ Job            │ Post: the finished job
        ▼                │
 ┌─────────────────────────────┐
 │ Workers (at most 4)         │  image decoding, App::Spawn
 └─────────────────────────────┘
```

An event changes signals. The widgets that follow them ask for a layout or a repaint. The next frame is painted into a
`Frame`, a plain list of things to draw, and the render thread draws it.

## Modules

| Directory | What it holds |
|---|---|
| `include/mimikit` | The public API |
| `src/core` | Small types that all parts share: input events, `TextInputClient`, `FontFace` |
| `src/reactive` | The dependency graph behind signals |
| `src/scene` | `Frame`, what the UI hands to the renderer, and `Bitmap` |
| `src/text` | Shaping, line layout, text editing, rasterizing glyphs |
| `src/image` | Decoding images and animations |
| `src/ui` | `Widget`, `Root`, layout, painting and all widgets |
| `src/platform` | The window system as an interface, with the backends `wayland` and `linux` (fonts, desktop portal, accessibility) |
| `src/renderer` | The graphics API as an interface, with the backends `vulkan` and `opengl` |
| `src/app` | Connects all of it: `App`, `Window`, `RenderThread`, `WorkerPool` |
| `src/testing` | The library for the tests of apps: an `App` on a platform in memory |

Which module may include what is in [design.md](design.md#layers), and `tests/check_includes.py` checks it.

## Threads

| Thread | Owns |
|---|---|
| UI, the main thread | The event loop, windows, widgets, signals, the `Shaper` |
| Render, one per process | The renderer: the Vulkan device or the OpenGL context, swapchains, the glyph atlas, textures |
| Workers, started when needed | A job while it runs |

- `Platform::Post` is the only way back to the UI thread, and any thread may call it.
- A job has one owner at a time: the queue, a worker, then the task that finishes it. So it needs no lock, and it is
  always destroyed on the UI thread, as it may hold signals.
- `~App` drops the jobs that wait and waits for those that run.

## The life of a frame

1. Something changes, or the compositor sends a new size: the window is marked dirty.
2. The UI thread lays out and paints the widgets into a `Frame`.
3. The render thread draws it, applies the surface state that belongs to it, and presents.
4. The compositor's frame callback allows the next frame.

One frame per window is in flight, and any number of changes in between become one frame. Without changes nothing is
drawn. A frame always redraws the whole window.

**Surface state travels with its frame.** `vkQueuePresentKHR` and `eglSwapBuffers` commit the `wl_surface`, so
`ack_configure` and the viewport size are captured with the frame and sent right before its present. The UI thread
commits a surface only once, when it creates the window.

**Presenting does not block.** The present mode is `MAILBOX`, or `FIFO` where there is no other, and the swap interval
of OpenGL is 0. The frame callbacks set the pace, so a hidden window draws nothing.

**Destroying GPU objects.** OpenGL keeps what a frame in flight still uses. With Vulkan, what a frame in flight may
still use goes into the deletion queue, which destroys it after the last frame that used it.

## Windows and the event loop

`AppCore` does the work behind `App`. It gets the platform, the render thread and the fonts from outside, so tests give
it fakes. Each window is a `Window` with a `Root`, the top of its widget tree. Tasks and callbacks refer to a window by
id, never by pointer, as it may be gone.

`Platform::Run` runs the waiting tasks, then sleeps in `poll` until there is an event, a task, a timer, a key to repeat,
a clipboard transfer or a message on the session bus or the accessibility bus. An idle app does not wake up.

**Code of the app** runs on the UI thread inside a `Batch`, so effects run before the next event. The exception is the
`work` of `Spawn`.

**The frame of a window** (`WindowMetrics::frame`) says whether the app has to draw the title bar, and in which state
the window is. The Wayland backend takes it from xdg-decoration and from the states and capabilities of xdg_toplevel.
All of them wait for the next `xdg_surface.configure`, like the size, and reach the app through `OnConfigure`. Without
xdg-decoration the app draws the bar; with it the compositor does until it says otherwise. Sizes that the app gives are
of the content: the platform adds the bar's height, and remembers the content's size while the window floats, to go
back to it when the compositor leaves the size open.

**Fullscreen** is the choice of the compositor: `WindowOptions::fullscreen` asks for it, and `OnFullscreen` sets the
signal to what came of it. A `Window` remembers what it last asked for or was told, so passing the answer on asks for
nothing. Two kinds of `xdg_surface.configure` are no answer, although they have a state too:

- One from before the request. A `wl_display.sync` is sent right before it, and only what comes after its `done` counts.
- One without fullscreen before the first frame of the window was shown, as some compositors wait for that. The next one
  may come right after the frame callback, so another `sync` follows that before "no" counts.

**Maximizing** works the same way, with a `sync` of its own (`AskedState` in the Wayland backend). While the window is
fullscreen, "not maximized" is not passed on either: some compositors drop that state meanwhile and bring it back later,
and an app that saves the signal would lose it.

**The pointer over a fullscreen window** is hidden by `Window`, not by `Root`, which goes on saying which shape it should
have. One task waits at a time: when it runs, it hides the pointer, or waits again if there was a movement meanwhile. So
a pointer that comes to rest costs two wakeups at most, and moving it does not add a task for each event.

**Closing a window** does not wait for the GPU. The render thread destroys its target first, then the UI thread destroys
the platform window. So the platform must outlive the render thread, which must outlive every `Window`.

## Signals

Each signal, computed and effect is a node in a graph, with edges to what it read in its last run.

- `set` marks everything that depends on the signal as stale and queues the effects among it.
- They run when the outermost `Batch` ends, oldest first, and each only if something it read really has a new value. So
  an effect never sees a half-updated state.
- A computed is computed when it is read.
- An effect that keeps triggering itself is stopped after about 100 runs in one update. Debug builds assert.

## Widgets

A function such as `Button(...)` returns an `Element`, which owns one `Widget`. A widget owns its children and the
effects that follow its props, so destroying a tree unsubscribes it. Building a tree needs no window.

`Root` connects a tree to its window: it lays it out, paints it and hands out events. What it needs from outside, such
as the clipboard, it asks of its `RootHost`. Painting must not run handlers of the app, so what it finds out, such as
that the end of a `ListView` is near, goes to them through `RootHost::Post`.

### Layout

`Measure` asks for the size of a widget within limits, `Arrange` gives it its place. Measurements are kept until
`RequestLayout`. A change of the look alone calls `RequestPaint` and lays out nothing.

- A `Column` or `Row` measures the children that do not grow, then shares what is left among those in `Grow`.
- A `Row` that is too narrow shrinks its children towards their `MinWidth`, each by its share of what they can give up.
- `Grow` and `Percent` set a value on the widget that the container around it reads. A widget cannot take a percentage by
  itself, as the bounds it is given may be its own width or that of the container. A container with such a child takes
  all the width it is offered, so that the percentage is the same when it is measured and when it is arranged.
- A `Table` finds the widths of its columns from the smallest width of each cell and the one it would like without a
  limit. Neither depends on the width of the table, so tables in each other stay cheap to measure. What is left of the
  table's width goes to the columns that grow, by their factors, or else to those that expand, by what they hold.
- `Widget::limits` tells a container how small and how large the app lets a widget be, so that `Grow` gives the rest to
  the others.
- What `Show` and `FirstThatFits` hide is out of the tree, so that nothing else needs to know of hidden widgets.
  `FirstThatFits` measures it all the same: a change in it reaches the widget through `Widget::Hold`. So does a `Fade`,
  whose child leaves the tree as soon as it starts to vanish, but is painted until it has: `Widget::PaintFaded`.
- `If`, `Show`, `For` and `Dialog` are *transparent*: the `Column`, `Row` or `Stack` around them sees through them.
- A `Stack` hands the pointer to a child further down where the upper ones hold only what `Widget::only_places`, such as
  the empty room of a `Column`.

`For`, `ListView` and `Reorderable` match old and new items by key, so rows move instead of being built again.

### Painting

- `Painter` puts edges on whole physical pixels, so they stay sharp at a scale such as 1.25.
- `AppOptions::zoom` lives in `Window` (`src/app/window.*`) alone, which converts every position and size between the
  platform and the widgets. The frame has the scale of the screen times the zoom, so widgets, text and renderers see just
  another scale. What is new between a window and its platform must be converted there too.
- Widgets take their colors from the `Theme` while they paint, so a new theme only repaints.
- `AppCore` makes the `Theme` from that of the scheme and the colors in `AppOptions`: the background, the sidebar and the
  text first, and then the marks and the accent, which are fitted to them. For a sidebar with a text of its own it makes
  another one (`ThemesOf`), which `Painter::theme()` returns while a `Box` or `SidePanel` with that fill paints its child.
- In a selected row that has the accent color, `Painter::theme()` returns the colors of `OnAccent` instead. So what has
  colors of the theme stays readable there, and no widget needs to know where it is.
- What lies outside of the clip is not painted.
- Animations ask for the next frame while they paint. Out of view or in a hidden window they stop by themselves.
- A widget moves what slides with `Widget::Slide`, which jumps if the user wants less motion. The `Root` does the same
  for the wheel. What fades, the bar of an unknown progress, a `LoadingLine` and the momentum of a touchpad stay
  as they are.

### Events and focus

- **Pointer**: goes to the deepest widget under it. A press captures it until the release. Hover is updated after each
  layout too, as widgets move under a resting pointer. The widgets around the hovered one hear of the pointer through
  `OnPointerWithin`, so a `ListView` highlights a row also while the pointer is over a button in it.
- **Keys**: go to the focused widget, then up through the widgets around it, and at last to the shortcuts of the window.
  Each widget may have `shortcuts()`, as a dialog and a `Shortcuts` do, which the `Root` runs before the `OnKey` of that
  widget. A held key only repeats the shortcut that its press ran. A `TextField` has none while it has a preedit.
- **Tab**: moves the focus in tree order, between the widgets whose `tab_stop()` is true. A widget that is
  `focusable()` but no tab stop gets the focus only by a press or `TakeFocus`, and a new dialog passes it over. From
  there, and after the focused widget went away, Tab goes on from its place.
- **A widget that stops being `focusable()`**, as one that is disabled, loses the focus. It gets it back once it is
  focusable again, unless the user or the app has moved the focus meanwhile. A press beside it counts as that too.
- **`FocusHandle::Focus`** leaves a request, which the effect of the widget answers. One without a widget yet waits for
  it until the next press of a key or a button, so that a field that appears much later does not take the focus. A new
  widget gets it in the next `Paint`, once it is arranged.
- **Wheel**: goes to the innermost widget that can still scroll that way. A wheel glides, a touchpad scrolls at once and
  the view goes on for a moment when the fingers leave.
- **Swipe**: once a press has moved to the side, the `Root` looks for the innermost widget that `CanSwipe` that way,
  unless what is pressed `drags()` itself. That widget takes over the press, whose first owner gets a `kLeave` and so no
  click. Fingers on a touchpad do the same without a press. Over a widget that can be swiped, their first few pixels are
  held back and decide between a swipe and scrolling, for as long as they stay on the touchpad. The `Root` remembers the
  one widget that a swipe left open, and closes it.

An event handler must not destroy its own widget. It changes a signal, and the effect that removes the widget runs after
the handler.

### Rich text

`Text` and `RichText` are the same widgets. Both show a `StyledText`: the text, its fonts and sizes, and its
`TextDecoration`s, which are the colors, backgrounds and lines. Only the first two are shaped, so a change of a
decoration repaints and lays out nothing. The lines and backgrounds are plain rectangles, so the renderers know nothing
of them.

A text with links is an `InteractiveText`, like one that can be selected. Tab goes from link to link in the one widget:
`Root::MoveFocus` asks `Widget::MoveFocusWithin` first, and `FocusArea` is where the current link starts. A text that has
links but cannot be selected leaves the pointer to what is around it, except over a link, so that a press beside one
still selects the row of a list.

### Selectable text

A `Text` that is selectable or has links is an `InteractiveText`, so that a plain one carries nothing for it. It keeps a `TextEditor` as the
model of its selection, edits nothing with it, and lays out the editor's text, whose tabs are spaces and which has no
control characters, so that byte offsets are the same in both. A new text makes a new editor. The widget is
`focusable()` but no tab stop without links, and has no `text_input()`, so no input method turns on. It opens its own menu, and takes
only the keys that act on the selection, so that the others reach what is around it. During a drag the views around it
scroll while the pointer is past their edges, as a `TextArea` does (`scrolls_at_edges()` and
`scrolls_only_past_edges()`; a `Reorderable` scrolls near the edges too); it keeps the pointer in window coordinates and
extends the selection while it is painted, as what is under a resting pointer changes then.

The color behind selected text is as light or dark as what is below it, not as the theme (`SelectionOn`): a `Box` with a
color of the app tells it by `Painter::fill()`. The letters keep their colors, but for those that could not be read on
it (`ReadableOn`). A color of the app (`SelectionAreaOptions::color`) is taken as it is, and only the letters are
fitted.

A `SelectionArea` makes one selection of those of the texts in it. It keeps where that starts and ends, as the ids of
two texts with an offset in each, and gives the `TextEditor` of each text its part. The text that was pressed keeps the
pointer and hands the drag to the area, which finds the nearest text. It goes over its texts anew each time, in the
order of the tree, so that they may come and go. If the text at an end goes, or one in the selection changes, nothing is
selected any more. Nor is it if a `ListView` leaves out rows between the ends (`Widget::LeavesOutBefore`), as a copy
would have a gap that nobody sees. A drag past the edge of a view scrolls the views in the area first, and then those
around it.

### Scrolling and long lists

A `Scroll` lays out its content once and only moves it while painting. So `bounds()` below a `Scroll`, a `ListView`,
a `Swipeable` or in the panel of a `SidePanel` are not window coordinates: use `FromWindow` and `ToWindow`.

A `ListView` has only the rows in view, one more on each side, and the focused one. Rows can have any height, so its
position is not a distance from the top but a row and an offset from it. Scrolling therefore costs the same however long
the list is. Only the scrollbar is an estimate.

Where several rows can be selected, the list keeps the places of the selected items, sorted, and finds them again from
the keys when the items or the signal change. So painting costs the same however many are selected. A change by the user
is taken before the signal is set, so that only a change by the app moves the list.

### Dialogs, popovers, popups and tooltips

| | What it is | Can leave the window |
|---|---|---|
| Dialog | A second widget tree in the same `Root`, a *layer*. The top layer gets all input | No |
| Popover | A layer too, or with `takes_focus = false` a *card*, which takes only the pointer | No |
| Popup: menus, the list of a `Select` | A window of its own with its own `Root`. There is at most one | Yes |
| Tooltip | Drawn by the `Root` above everything else, takes no input | No |

A card belongs to the tree of its owner: it is drawn right above that tree, below the layers over it, and takes the
pointer only while that tree has the input. The focus and the keys stay in the tree. A press on a card leaves the focus
where it is (`Widget::keeps_focus`), but ends the composition, so that what a list selects at the press comes after it.
So does the release, for a click. A layer or a card that has a place beside its owner finds it in
`Widget::OnOwnerArranged`, in each paint, as scrolling moves the owner without a layout. A card closes once the focus
has left its owner, which `Widget::OnFocusSettled` tells it after that is settled in the paint.

A popup follows the widget that opened it and closes when that goes out of view. Its content may live a little longer
than that widget, so it must only share signals with it.

What a tooltip shows is a widget of its own that no `Root` holds. A link in a text has one too, though it is no widget:
the `Root` asks `Widget::LinkSpotAt` on its way up from what is under the pointer, before `Widget::tooltip`.

A `Swipeable` lays its actions out beside itself, out of its clip, and moves the view over them as a `Scroll` does. While
they grow, only what is painted differs from that.

A row that is dragged in a `Reorderable` keeps its place in the layout; only what is painted moves.

### Side panels

`Divider` is the line that the user drags in a `Split` and a `SidePanel`. It lies over both sides, and knows how long the
panel may be: the signal of the app has the length that was chosen, and `Fit` the one that there is room for.

A `SidePanel` arranges its panel at its place also while it is hidden, and moves it as a `Scroll` does. So only docking
and undocking lay something out, and Tab and a `FocusHandle` find what is in a hidden panel, which then slides in.

- What holds a floating panel open: the pointer, a press, a popup or a dialog of the panel, and the focus, unless a
  click gave it to something that takes no text (`Root::HoldsOpen`). So does a dialog that will give such a focus back.
  It is asked again in each paint, as a popup can end without an event here.
- A pointer that went past the edge of the panel, out of the window, holds it open too, until it comes back elsewhere.
  The `Root` then asks for a frame (`Root::InvalidateOnReturn`), as what is hovered may be outside of the `SidePanel`.
- Hiding takes the focus out of the panel for good. If it could come back, it would open the panel again.

### The title bar

Where `WindowFrameState::title_bar` says so, the `Root` draws the bar itself (`src/ui/title_bar.hpp`). `AppCore` tells it
the state right before each `Paint`, so that bar and size always match, and `set_frame` therefore asks for no frame. The
bar is a widget tree of its own, neither content nor a layer:

- The content and every layer are arranged below it, so their top is not 0. `Root::window_size` is still the whole window.
- It takes input also while a dialog is open, and never the focus. Tab does not reach it.
- A press near a resizable edge resizes the window. This comes before the bar and the content: nothing under the edge is
  hovered or pressed, so a scrollbar at the right edge loses that strip.
- A move, a resize and the window menu may swallow the release, so the `Root` ends the press at once.

### Accessibility

A `Root` is an `AccessibleSource`: it tells assistive technology what the window holds, as a list of nodes. The list is
made anew each time somebody asks and never otherwise, so widgets keep nothing for it. `AppCore` gives the `Root` of each
window and popup to the platform, and says after each paint and each change of the window's focus that it may differ.

- `Widget::Describe` fills in what a widget knows of itself; the `Root` adds the place, the focus and whether it is seen.
  `Widget::DescribeItem` is for the items of a list, a menu, a `Segmented` or a `ChoiceGrid`, which have a node of their
  own around that of the widget they hold. Their id is that of this widget with a `part` of 1, so it stays when items
  come and go.
- `Widget::DescribeParts` is for what can be used on its own but is no widget: the links of a `RichText`, which are nodes
  below that of the text. Their `part` counts from 2 by their place, so it names another link after one before it went.
  The one that Enter opens has the focus in place of the text.
- A group without a name is left out, and so are an empty text and a picture without a name. What is in them goes to the
  next node above. What can have the focus is always there.
- A name comes from the app (`AccessibleName`) or the widget, then from the texts and pictures in a control or an item,
  which then have no node, then from the placeholder, and at last from the tooltip. A tooltip that is not needed as a
  name is the description.
- A dialog is a node below the window. What it covers stays in the tree.
- A toast is a `kNotification`, which the bridge announces when it appears, as it does not get the focus.
- `Root::Perform` does what the user could do now: nothing to a disabled node, behind a dialog or, but for closing it,
  while a popup is open. `Widget::OnAction`, `OnItemAction` and `OnPartAction` do the rest, by the way a click or a key takes.
- `kSetSelection` and `kReplaceText` have offsets of the document as it was read, without a preedit. They end a
  composition, which changes where those are, so the `TextEditor` does both at once. It is an edit like any other: one
  undo step, told to the app by the `value` and to the input method as made by somebody else.
- An action is no input, so a popup that it opens is asked for with the last press of a key or button. If the
  window system refuses it, it is closed at once like any other.
- **The text of a `TextField`, `TextArea` or `Text`** can be read letter by letter, by the `WidgetText` that the widget is.
  It is the document without a preedit, though its letters are where they are shown, after the preedit too. A node only
  has a `text_revision`, a count of the changes of the text and the selection, so that making the tree copies no
  document of a field. The text of a `Text` is its name too, and copied.
- **The content of a password field is never told**, and neither is its length or that it changed: `accessible_text` of
  one is null.
- **What changes a node must be told**: the platform looks again after each paint, and `Widget::AccessibleChanged` tells it
  of a change that does not show.

## Text

```
text -> paragraphs -> bidi levels, scripts, fonts -> HarfBuzz -> lines -> glyphs on screen
        \______________ PreparedText _____________________/   \_ TextLayout _/
```

- **`PreparedText`** depends on the text and its styles: fonts and sizes, each from a byte on. Only those cut a text into
  pieces to shape. Direction, line breaks and grapheme clusters are found in the whole paragraph, and a cluster has the
  style of its start. **`TextLayout`** wraps it to a width, so a new width is cheap. `LineOptions` say how. A line that
  is to be higher or lower than its fonts gets another ascent and descent, so what draws or finds a line knows nothing
  of it.
- **Fonts** are picked per grapheme cluster, with fallbacks for characters that the first font lacks. Shaping works in
  font units without hinting, so layout does not depend on the scale.
- **Marks may come in any order.** Where a font has a composed letter but not the marks as they were typed, such as ệ
  for ê and a dot below, the shaper hands HarfBuzz the composed one (NFC). Byte offsets stay those of the text.
- **`DocumentLayout`** is for a `TextArea`: it keeps the layout of each paragraph and redoes only those that changed.
- **`TextEditor`** has the document, selection, preedit and undo history, and knows neither fonts nor widgets.
- **`TextEditBase`** is what `TextField` and `TextArea` share: the editor, input methods, clipboard, keys and menu.

Offsets are UTF-8 bytes on code point boundaries. The caret moves and deletes by grapheme clusters.

If the app changes the text in answer to an edit, as an effect that limits the length does, the change joins the undo
step of that edit.

## Input methods

`TextInputState` decides what a `zwp_text_input_v3` is told and when. It knows no Wayland, so unit tests replay the
event sequences of real input methods. The rules it follows are in [design.md](design.md#rules-for-the-wayland-backend).

- Changes are only noted when they happen. `Flush` sends them at the end of each event or task, as one commit.
- When the field changes, `disable` is sent on its own before the new `enable`. Else the input method would carry its
  composition over.
- When the focus or the input method goes away, the preedit stays as text.

## Input on Wayland

`WaylandSeat` turns the events of one `wl_seat` at a time into the types of `src/core/input.hpp`: the first that the
compositor announced of those there are. When it goes, all that belongs to it goes too (pointer, keyboard, text input,
clipboard devices, serials, popup grabs), and the next one is taken.

- The key repeat is up to the client, so the event loop has a timer for it.
- Dead keys and Compose are put together by libxkbcommon, with the table of the locale, which is only read at the first
  such key. An input method that does it itself keeps these keys.
- With Ctrl held in a non-Latin layout, a key counts as the letter another layout has on it, so Ctrl+C works.
- The clipboard uses non-blocking pipes that the event loop polls. An owner that never answers blocks nothing.
- This app's own clipboard text is pasted without a pipe. A compositor drops a copy with an old serial without a
  word, so the source offers a type of its own, and a selection without it means that another client has it. Until
  the compositor has answered the copy (`wl_display.sync`), it may still name an older selection, so the own text is
  pasted. From then on, what it named last decides.
- `WaylandActivation` brings windows to the front. A token that the app asks for itself names the window that has the
  focus and the serial of the latest input, as compositors do not believe it otherwise. A link or file that is
  opened waits for one.
- Files that another app drags are only accepted where a widget takes them: each motion asks the `Root`. Their list
  comes through a pipe after the drop, and goes to the widget that is there by then.
- The primary selection is always pasted through the compositor, also this app's own text, as only its offer says whose
  text it is.

## Images

Decoding runs on a worker, when an image is first painted, at the size it is shown at. All copies of an `ImageSource`
share one `ImageState`.

- PNG, JPEG, WebP and GIF are only halved while decoding, and scaled by the GPU to the exact size. An SVG is drawn at
  the exact size.
- A color bitmap lives as long as a widget has it. Of those out of view, the `PictureMemory` of the window keeps 64 MiB:
  an image that comes back after that is decoded again. Animations are not let go of, as they would start anew.
- The mask of an icon is small and stays with its source.
- An animation keeps the frame it shows and the next one, never all of them. One whose frames take longer to decode than
  they are shown stops at its last frame once it is a second behind (`DecodeDebt`).
- **Files are untrusted.** Sizes are checked before memory is allocated.

An SVG is read and drawn by mimikit itself, in `src/image/svg_*`:

1. `SvgDocument` reads the XML into a flat list of elements, and the style sheets into rules. It opens no file, and what
   mimikit does not draw is left out here, attributes too: a new one that is read has to be named in
   `kAttributeNames`.
2. `DrawSvg` walks the elements and calculates the style of each as it gets there. A `<use>` is walked again, not copied.
3. An `SvgPath` is flattened to lines, stroked into an outline if needed, and filled into the coverage of each pixel.
4. A color or gradient is composited through the coverage. A group with opacity or a mask gets a layer, which is never
   larger than the picture. The group is measured first to size it, and the bounds are kept outside of `<use>`, clip
   paths, masks and markers, so that nested layers do not each measure all within them.
5. A marker is walked again at each vertex of the lines that have it. As markers nest like `<use>` does, the lines of a
   shape are not held in memory meanwhile.

A small file can ask for endless work, so all of these are limited: the elements, how deep they nest, the selectors of
the style sheets, the memory of the layers, and the work as a whole, of which a larger picture gets more. Whatever takes
time in the renderer calls `Charge` for it, also what is done again for each element that inherits or refers to it, and
past the limit the drawing is an `Error`.

## Video

The app decodes, and gives each frame to `VideoStream::PushFrame` on a thread of its own. `VideoState` is what the copies
of a stream and its widgets share.

- **The pushing thread does the work**: it makes a `Bitmap` of the frame, halved like a photo for the largest size that a
  widget shows it at. Each widget tells its size while it paints.
- **One frame waits** for the UI thread, under a lock, and a newer one replaces it. So memory does not grow while the UI
  thread is behind. While no `Video` shows the stream, the frame waits for the next one without waking the UI thread.
- `App::Post` then has the widgets repaint. Each asks once until it was painted, so a video out of view does not keep the
  window drawing.
- `VideoState` has no signal, which only the UI thread could destroy: a decoder may drop the last copy of a stream.
- A frame is drawn as any other `Picture`, so its texture goes with its bitmap, see [Drawing](#drawing).

## Renderers

`ChooseRenderer` picks one when the app starts, on the render thread, from `AppOptions::renderer` or the environment
variable `MIMIKIT_RENDERER`:

- **By itself** it tries OpenGL on a GPU, Vulkan on a GPU, OpenGL on the CPU and Vulkan on the CPU, as either may run on
  the CPU although the other one has a GPU.
- **One that was asked for** is used even on the CPU. If it does not start, the other one is, and `on_warning` is told.
- If none starts, each window reports the reasons of both.

Both draw the same `DrawList` with the same instances, and must give the same pixels. The shaders exist twice, as
Vulkan's in `src/renderer/vulkan` and OpenGL's in `shaders.hpp`, so change them together.

The OpenGL renderer has one context for all windows. EGL needs the `wl_display` for it before there is a window, so the
renderer gets that when it is made. In OpenGL the rows of a window go up, so it is drawn upside down, scissors too; an
image that is read back is not.

## Drawing

`Frame` is a list of rounded rectangles, strokes, glyph runs, pictures, clips and groups, back to front, in logical
pixels.

- Neighbours of the same kind and clip become one instanced draw call.
- Rounded corners, shadows and strokes are computed in the shader from the distance to the outline.
- The edges of a clip are a scissor. Its round corners, of the innermost clip that has some, are computed in every
  fragment shader from constants of the draw call.
- Colors are blended in sRGB space, as browsers do.
- A group is translucent as one. It is drawn into a layer, an image as large as the frame, which is then drawn as a
  picture. Groups in each other need one layer each. A layer is made for the first frame with a group. In OpenGL the
  windows share the layers, which go after some frames without groups or once the render thread is idle. In Vulkan each
  frame in flight has its own, and the first frame without groups frees them all. They are large, so widgets have groups
  only while something fades.

`DrawList` turns a frame into instances and draw calls, and `GlyphAtlas` knows where each glyph is. Both know no graphics
API: the backend owns the images and copies the pixels into them.

**The glyph atlas** is shared by all windows: one image for coverage, which also holds icons, and one for color glyphs.
An image starts at 512 x 512 and doubles up to 4096 x 4096, and is then emptied, as it is where a larger one cannot be
made. Each time a new image takes its place, as frames in flight still read the old one.

**Pictures** have a texture each, shared by all windows and freed once nobody holds the bitmap.

**Releasing while idle.** Once its queue has been empty for 100 ms, the render thread calls `Renderer::ReleaseUnused`,
as the next frame may be hours away. It frees the textures of bitmaps that are gone, the layers of OpenGL and, with
Vulkan, the copies that new pictures went to the GPU through. With OpenGL it calls `glFinish` if any of those were
freed, as a driver may give no memory back to an idle context without it. Not sooner, so that a smooth animation does
not wait for the GPU after each frame; and only once, so that an idle app does not wake up again. The widgets of a
closed window let go of their bitmaps only after its target was removed, so `AppCore` calls
`RenderThread::ReleaseUnused` once they are gone.

## Desktop services

All of these speak D-Bus through sd-bus and never block. The first three go through the desktop portal.

Another process can send a signal straight to the app, whatever the sender in its match rule. So a `NameWatch` follows the
owner of each service, and a signal is only taken from it.

- **Light or dark**: the first frame waits at most 100 ms for the answer, so that a window does not start light and then
  turn dark.
- **Less motion**: the `reduced-motion` setting, from the same connection. Nothing waits for it.
- Both settings are asked for again when a portal starts late or restarts. Only the first questions may start one: a
  portal that crashes when asked would else be started without end.
- **File dialogs and links**: a `PortalRequest`, each with a connection of its own to the bus. Closing that makes the
  portal close the dialog.
  One for a directory first asks for the version of the portal, as an old one would let the user choose a file.
- **Accessibility**: AT-SPI, for screen readers and the like, see below.

### AT-SPI

A window has an `AccessibleSource` (`src/core/accessibility.hpp`), which describes its content on any platform. On
Linux:

- **`AccessibilityStatus`** follows `org.a11y.Bus` on the session bus from the first source on, and never starts that
  service. While nobody needs accessibility, no tree is read and there is no other connection.
- **`AtspiBridge`** connects to the accessibility bus when it is needed and answers there. Its answers come from the
  tree that it read last, so a client sees the same content in calls and in events.
- **`AtspiTree`** turns a tree into roles, states and interfaces of AT-SPI, and `CompareTrees` finds what to tell
  about a change. Both know no bus, so unit tests cover them.
- **`atspi_text.hpp`** finds the characters, words and sentences of a text, also without a bus.

`AccessibleChanged` only marks the window. Before the event loop sleeps, and before a request is answered, `Flush` reads
each marked window once, compares it with the tree before by `AccessibleId`, and sends the events. The focus is told
last, and only of the active window. While a list, a menu, a `Segmented` or a `ChoiceGrid` has the focus, its chosen item
is told as its active descendant, which Orca follows; where several can be selected, the current one, selected or not.
The windows are read at most every 50 ms, as an animation changes one in every frame.

Requests about a text do not use the last tree: they ask the source for the text as it is now, so that no offset is
wrong. AT-SPI counts characters (code points), and the source bytes, so each request converts. A password field does not
offer its text at all. Each text has the `Hypertext` interface, as clients keep what a node offers and links may come
later.

Of the node with the focus, the bridge keeps a copy of the text. When its `text_revision` changes, `CompareTexts` finds
the one place that differs and tells what was deleted and inserted there, and then the cursor and the selection.

A request such as a click may change or close anything. So nothing keeps a pointer into a tree, or to a window, over
`AccessibleSource::Perform`.

An object path holds the number of the window, the widget and the part: `/org/a11y/atspi/accessible/1_25_0`. All windows
are children of the application, popups too. An open popup is told as the active window, as it gets the keys.

## Tests of apps

`src/testing` is a static library of its own. It has a real `AppCore`, `Window` and `Root` on a `TestPlatform`, with a
renderer that draws nothing.

- `Harness` finds widgets in the tree of `AccessibleSource`, and uses them by the events of a `WindowDelegate`.
  `AccessibleSource::IsUnder` tells whether the pointer reaches one.
- `Platform::Now` is the clock of the UI thread, so the `TestPlatform` can stop it. Code there never asks the system
  for the time.
- The `WorkerPool` has no threads: `Settle` runs the jobs. It also waits for the render thread, which hands closed
  windows back.
- An animation asks for a frame after each frame, so without time passing it would never end: `Settle` shows only a few
  frames, and `Advance` goes on with them.

## Errors

Whatever can fail returns `std::expected<T, Error>`. An error on the render thread is posted to the UI thread and
reaches `AppOptions::on_error`. A glyph or picture that cannot be drawn is left out and told once to `on_warning`.
