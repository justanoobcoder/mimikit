# Architecture

How the code works today. Why it was built this way, and what comes next, is in [design.md](design.md).

## Modules

| Directory | What it holds | May use |
|---|---|---|
| `include/mimikit` | Public headers: geometry, colors, errors, signals, `Prop`, `Element`, the widgets, `ImageSource` and `App` | The standard library |
| `src/core` | Implementation of the public headers, and small types that every part uses, such as input events, and `TextInputClient`: a text field as an input method sees it. `FontFace`: a font file in memory, shared by both threads without a lock | |
| `src/reactive` | The dependency graph behind signals, computeds and effects | |
| `src/scene` | `Frame`: everything needed to draw a window once. `Bitmap`: a decoded image, shared between threads | |
| `src/image` | [Decoding images](#images) and [animations](#animations), and what an `ImageSource` holds | libpng, libturbojpeg, libwebp and lunasvg |
| `src/text` | `FontProvider`: the font database as an interface. `Shaper`: text to glyphs. `PreparedText` and `TextLayout`: lines. `TextEditor`: a line of text being edited. `GlyphRasterizer`: glyphs to bitmaps, on the render thread | FreeType, HarfBuzz, FriBidi, libunibreak |
| `src/ui` | `Widget`, `Root`, the widgets, layout, `Painter` and the constants of the style | |
| `src/platform` | `Platform`, `PlatformWindow`, `WindowDelegate`: the window system as an interface | |
| `src/platform/wayland` | The Wayland backend | Wayland, xkbcommon and Linux input headers |
| `src/platform/linux` | `FontconfigProvider`, `SessionBus`, `PortalSettings`, `PortalFileChooser` | fontconfig and sd-bus headers |
| `src/renderer` | `Renderer`, `RenderTarget`: a graphics API as an interface; the packer of the glyph atlas | |
| `src/renderer/vulkan` | The Vulkan backend and its shaders | Vulkan headers |
| `src/app` | `RenderThread` and `Window`, which connect the interfaces; `WorkerPool`; `App` and `AppCore` | |

`tests/check_includes.py` enforces the last column. The renderer receives a native window as two `void*`, so it needs no
Wayland header and the Wayland backend no Vulkan header.

## Threads

| Thread | Owns |
|---|---|
| UI (the main thread) | The event loop, `Window`, `PlatformWindow`, the widgets, `Root`, signals, the `Shaper` |
| Render (one per process) | The Vulkan device, swapchains, the glyph atlas, every `wl_surface.commit` after the first |
| Workers (at most 4) | The `work` of a [background job](#background-jobs) while it runs |

- The UI thread is the main thread because macOS requires it, and Windows ties windows to the thread that made them.
- One render thread is enough: a GUI frame is a few draw calls, so recording commands in parallel would add
  synchronization and gain nothing.
- The render thread creates the renderer itself, so loading the GPU driver overlaps with setting up the window.
- `Platform::Post` is the only way back to the UI thread, and callable from anywhere.

### Background jobs

`App::Spawn` wraps `work` and `done` in a `detail::Job`, which also keeps the result, and queues it on the `WorkerPool`.
A thread starts only when more jobs wait than threads are free, up to four, then stays and sleeps on a condition
variable. Workers take jobs in the order queued.

A widget's jobs take the same way, see [Widgets](#widgets) of images, but without `App::Spawn`: they hold what they
need themselves.

A job has one owner at a time: the queue, the worker that runs it, then the task that the worker posts, which finishes
it in a `Batch`. So it needs no lock of its own, and it is always destroyed on the UI thread, as `done` may hold
signals: by that task, by the platform if the task never runs, or by the pool's destructor if no worker took it. That
destructor first drops the jobs that wait and then joins the threads.

## App

`App` is a thin shell around `AppCore`, which does the work over a `Platform`, a `RenderThread` and a `FontProvider`
that it is given, so that tests give it fakes. `App::Create` makes the Wayland platform, the Vulkan renderer and the
fontconfig provider; the renderer starts on the render thread while the fonts load. All windows share one provider and
one `Shaper`. `AppCore` keeps its members in the order that [closing a window](#closing-a-window) needs.

Each window is a `Window`, the `Root` that paints it and the host of that `Root`, found by an id. Callbacks and posted
tasks hold the id, never the window:

- The close button, and a window that cannot be drawn, post a task that destroys that window and its `Root`. Without
  windows left, the platform is told to quit. `Run` enters it again if a later task of the same turn opened one.
- `Quit` tells the platform only while `Run` is in it, so that no request stays behind for a later `Run`.
- The host of a `Root` that changed posts a task that invalidates its `Window`. The change may come in the middle of
  an update, where nothing must be painted.

### Where code of the app runs

All of it on the UI thread, inside a `Batch`, so effects run before the dispatch ends. The one exception is the `work`
of `Spawn`, which runs on a worker:

| Code | Called from |
|---|---|
| The builder of a window | `OpenWindow`, untracked, before it creates the window |
| A task given to `Post`, the `done` of `Spawn`, `OpenFile` and `SaveFile` | `Platform::Run` |
| `on_error` | Wherever the error is found: `OpenWindow`, a callback of a window, `Run` |
| `on_warning` | `Platform::Run`, in a task that the render thread posted |
| Effects and the functions of props | The end of the batch that changed what they read, or the call that made them |

Window callbacks that reach code of the app run in a `Batch`, which the `Root` or `Report` opens;
`AppCore::CallbacksFor` has all of them.

## Signals

`signal.hpp` has the templates, which only hold values. The graph is in `src/reactive`, one per thread: a node for each
signal, computed and effect, with an edge to everything it read in its last run. Each run drops the edges and collects
them again. An edge knows its place at both ends, so removing it takes constant time however many read a signal.

`Prop` (`prop.hpp`) holds a constant or a function. The library holds its members for the types that options use most,
which `widgets.hpp` declares as `extern template`, so that apps do not compile them in each file (`src/ui/prop.cpp`). An
option of another type works without that, and only costs compile time.

A change marks, then pulls. `set` gives the signal a new version, marks everything that depends on it as stale and
queues the effects among it. When a queued effect's turn comes, it first brings the computeds it read up to date, and
runs only if something it read has a new version. So it never sees a value that is only partly updated, and does not run
for a computed that came out equal. Computeds are otherwise computed only when read.

The queue is ordered by the age of the effects and drained when the outermost `Batch` ends, or at once without one.
Running effects and the first run of a new one count as inside a batch, so what they change takes effect after them.

So an old effect that reads an aggregate runs again after each younger effect that writes to it, also through a
computed. A computed avoids this only where it takes the place of the writing effects. A flush therefore does not stop
an effect for its runs alone: it leaves out one with more than 100 only when the runs of all effects also exceed 100
for each effect that ran in the flush. First runs do not count, nor do effects that were made and destroyed in it.

A node destroyed while it runs, or while its sources are being checked, is unlinked at once and deleted afterwards.

## Widgets and layout

An app builds its UI from the functions of `widgets.hpp`. Each returns an `Element`, which owns one `Widget` until a
container or a `Root` takes it. A widget owns its children and the effects that follow its props, so destroying a tree
unsubscribes it. A constant prop gets no effect. An effect only stores what it read and asks for a layout or a repaint,
so building a tree needs neither a window nor fonts.

A `Root` holds the tree of one window. `Root::Paint` lays it out in the window's size and appends it to a `Frame`
through a `Painter`. What it needs from outside, it asks of its `RootHost` (`src/ui/root_host.hpp`): to be painted
again, to show another pointer shape, to connect the focused text field with the input method and the clipboard, and to
report the first error of a widget, such as text for which there is no font.

### Layout

`Measure` returns the size a widget takes within constraints, whose maximum may be infinite; `Arrange` gives it its
place. A widget keeps its latest few measurements. `RequestLayout` clears them on the way up to the first widget that is
already waiting, `RequestPaint` clears nothing, and both tell the `Root`, which calls `Invalidate` of its host once
until the next `Paint`. `Arrange` returns at once for a widget that did not move, change
or get measured anew since the last time. So a new color lays out nothing, and a new label measures only itself and its
ancestors.

A `Column` or `Row` first measures the children that do not grow: a column lets them be as high as they like, a row
offers each all of its width. Growing children then share the rest by their factors, starting from nothing, not from
their own size. Without a bound on the length, the container reports one that gives each growing child at least its own
size when shared by factor, because it is arranged in a bounded length afterwards. Children that do not fit reach past
the end, and nothing clips them but a `Scroll` around them.

A `Box` with a fixed side reports that length, and keeps it when its place is larger: it draws and arranges its child in
the top left part of its bounds. Its smallest width is the fixed one too.

A row that is too narrow for that shrinks. `Widget::MinWidth`, kept like a measurement, is the narrowest a widget can do
with: its natural width unless it says otherwise (`OnMinWidth`). A text needs its longest word, or with a limit of lines
the ellipsis; a column the widest of its children, a row all of them side by side; a text field, a `Select`, a slider
and a progress bar a constant, and the field the room of its icon too; a list and an image nothing. The row measures
each child that does not grow without a limit too, and takes what is missing from them in proportion to their natural
width less their smallest one, so none goes below the latter. A growing child is never narrower than its smallest width:
one that would be is given that, and the others share what is left. A row that shrinks reports all of its width, so that
arranging it in that width gives the same result. A row that fits asks for no smallest width but those of its growing
children, and measures the others once.

### Changing structure

`If` and `For` are widgets that answer `transparent()`. A `Column` or `Row` places what is inside them as its own
children, through any depth of them, and then gives each a rectangle around its content with `Enclose`, which also marks
it as laid out, so that `RequestLayout` from a row passes it. Elsewhere, such as the content of a window, they are a
column without a gap. Hit testing never returns them, so a gap between rows belongs to the container. Painting, Tab
order and detaching walk the tree and need nothing special.

The template of `For` keeps a key and a `Signal` for each row, in the order of the widget's children. When the effect
runs, it matches the new items with them through a hash map, sets the signals of the rows that stay and reports where
each row was. The widget builds the new ones and hands the order to `Widget::SetChildren`, which moves the rows without
detaching them, detaches the others while the tree is still whole, and asks for a layout only if something changed. All
of it is linear in the number of rows. The rows that are gone are destroyed last.

A `Reorderable` ([below](#reordering)) gets its rows from the same template, through the `BuildRows` that it shares with
`For` (`src/ui/keyed_rows.hpp`).

The effect of an `If` or a `For` is older than any effect in its content, so it runs first, and a row that goes in an
update does not run its effects in it. Builders and keys run untracked.

### Text

A text widget keeps a `PreparedText`, which it makes again only when the text changes, and its `TextLayout`, which it
wraps again only for another width.

### Text fields

A `TextField` is a widget that is its own `TextInputClient`, around a [`TextEditor`](#editing-text), which does all the
editing. What it shares with a [`TextArea`](#text-areas) is its base class `TextEditBase`: the editor, `value`, input
methods, the clipboard, the common keys and the menu. The widget itself lays the text out, paints it and says which
offset is at a point. Every handler that may change the editor compares it before and after. Only a change marks the
layout stale, is told to the input method and asks for a repaint, and only a change of the text sets `value`, last, as
effects of the app may follow. An effect of the field gives the editor what `value` holds; for the field's own change
that is the text it already has, so nothing comes back. A text that the app sets while the input method composes ends
the composition, with the cause `other`.

An edit or a caret move by the user or the input method also scrolls the field into view, as Tab does.

What the app sets between an edit and the next frame is its answer to that edit, as from an effect that limits or
rewrites the text. `TextEditor::AmendText` makes it part of the undo steps on both sides, or undo would never get past
it. Later changes by the app are steps of their own. In a password field they clear the history, so that undo cannot
bring back a password that the app has cleared.

`DisplayText` is what is shown: the document with the preedit at the cursor, or for a password a dot per grapheme
cluster of both. It turns offsets of the document, while there is no preedit, and of the preedit into ones of the shown
text and back, so that the rest of the field need not know which it is. A click ends the composition before it looks for
the offset under the pointer, which changes nothing that is seen.

It draws the focus ring whenever it has the focus, however it got it. The icon is a child, which `HitTest` hides from the
pointer, and moves `ContentBox`, from which the caret, clicks and the text take their place. The hint is only painted,
while nothing is typed, and takes its room from the placeholder.

Its [context menu](#context-menus) acts through the same functions as the keys. Before it opens, the field ends a
composition in the same event dispatch, as a loss of the focus does, and does not wait for the popup to take the focus of
the window. The field stays the focused widget of its window meanwhile, so what is chosen reaches it: a paste is asked
for through its window and answered there, and the selection stays painted. The labels are `AppOptions::text_menu`,
which `AppCore` gives each `Root`.

The line is as high as the font of the style, and its baseline stays there, also when a fallback font is taller. The
input method asks for the caret right after an event, before any `Paint`, so shaping and scrolling to the caret happen
when the caret is asked for or painted, whichever comes first, and only after a change of the text, the caret or the
width. `Widget::ToWindow` then turns it into window coordinates, below a `Scroll` too.

`Root` calls `Widget::OnTabFocus` when Tab moves the focus, on which the field selects all. `OnFocusChange` cannot
tell this from the window getting its focus back, which must leave the selection alone.

### Text areas

A `TextArea` is the other widget on `TextEditBase`, with an editor of several lines and a
[`DocumentLayout`](#documents) of the shown text, wrapped to the width inside its padding. The text is laid out again
when it or that width changes, when the area is arranged or the caret is asked for, whichever comes first.

The offset of the text in its view is state of the widget. It only follows the caret after an edit or a caret move, so
scrolling away with the wheel or the scrollbar lasts until then: such a change sets a flag, which the next layout of the
text consumes. A value that the app sets leaves the view alone, unless it rewrites an edit. After a new size, the first
line in view stays first, and a caret that was in view is kept in it, if the area is the focused widget of its window,
also while another window has the focus.

`TextEditBase::ApplyInView` is for what leaves the view alone: a click, double or triple click, the press that opens the
context menu and Select all. Neither the area nor a `Scroll` around it moves. A drag keeps the area still too, but what
is around it follows the caret. A field of one line scrolls its own text to the caret after all of these.

`TextEditBase::StartDrag` keeps the offset of the press and whether it was a single, double or triple click. The drag then
selects by letters, words or paragraphs, always with all of the word or paragraph that was pressed: `SelectWords` and
`SelectParagraphs` of the editor take both ends each time, so nothing else has to be remembered.

A drag past the top or bottom edge scrolls by the time between frames, faster the further the pointer is, and asks for
the next frame only while there is more to show. A resting pointer needs no events for it.

Beside the caret the widget keeps its [affinity](#documents), downstream after every change that does not choose it, and
the x that Up, Down, Page Up and Page Down started from, until something else moves the caret. End on a wrapped line goes
before the space that the line wraps at, or without one, as in a broken word, upstream to the very end.

The area takes the wheel while it can scroll and hands it on at its ends, and has the `Scrollbar` of a `Scroll`. It can
be higher than a view around it, so revealing it has two parts: `Widget::FocusArea` gives the line of the caret, which
`Root` reveals instead of the whole widget in a view that the widget does not fit, moved into the area while the caret
is scrolled out of it. The first focus of a dialog or popup scrolls no text on purpose: the area shows its start, as
what is there is to be read, with the caret at the end until a key moves to it.

### Without a frame

With `frame` off, `TextEditBase` draws no background or ring and the padding of both widgets is 0, so a field is as high
as its line and an area as its rows. They still draw as far above and below as the padding would reach, for marks of
tall letters; a scrolled area only at the end of the text that has nothing scrolled away. An area leaves a strip at the
right for its scrollbar, whether or not the text fits, so that typing never wraps the text anew.

### Scrolling

A `Scroll` arranges its child once, as if not scrolled, in the child's own height. The offset is state of the widget,
and scrolling only asks for a repaint: nothing is measured or arranged, so its cost does not grow with the content. The
layout clamps the offset again when the content or the `Scroll` changes size.

So inside a `Scroll`, `bounds()` are not window coordinates. A widget reports how far it shows its children moved in
`scroll_offset`, which is applied by `Painter::PushClip`, by `HitTest` of the `Scroll` on the way down, and by
`Widget::FromWindow`, with which the `Root` translates the position of a pointer event. Re-arranging the content instead
would keep one coordinate system, but walk the whole content on every scroll.

The wheel goes to the widget under the pointer, also during a press on another one, and then up until a widget uses it;
a `Scroll` uses it unless it is at that end already. What a touchpad says is scrolled at once. A notch of a wheel is a
`Glide` of the `Root`: a `Transition` whose distance `Root::Paint` hands to the view bit by bit, through the same
`OnScroll` and before the layout, so that a `ListView` makes its rows on the way. Fingers that leave the touchpad while
they move start one too, of 1 s, whose length has it start at their speed; a wheel then begins anew. Further notches add
to the distance, one the other way drops what is left of it. A press, a key, a touchpad, a drag of the scrollbar, a
`Reveal`, a selection that moves the view and a dialog that opens end it. Keys bubble to a `Scroll` in the same way.
After Tab moved the focus, the next `Paint` asks every ancestor, from the inside out, to `Reveal` the focused widget. A
press is kept while the content moves under it, so its button looks released until the content is scrolled back.

The two axes of a scroll event are handed out one by one, each to the innermost widget that can use it, so a table that
only moves to the side does not hold up the page around it; there is a glide for each axis. Of what a touchpad says, the
smaller axis is left out while it is under half of the other, because fingers never move quite straight.

A `Scroll` with `horizontal` measures its child without a width limit first, and with its own width if that came out
narrower. It reports a least width of 0, as it can be any size. `bounds()` of the child then reach past the `Scroll` at
the right just like at the bottom.

A `Scroll` is focusable when its content does not fit and has nothing focusable, as in browsers.

`Scroll` and `ListView` share `Scrollbar` (`src/ui/scrolling.hpp`), which each of them hands its pointer events, after
letting it take the pointer on a strip at the right edge (`HitTest`). It goes by what was last painted: where the
indicator is, and whether there is one. It works along an `Axis`; a `Scroll` to the side has a second one, and both
leave out the corner where they would cross. During a drag it paints the indicator where the pointer has it, so the
grabbed point stays under the pointer whatever the content does.

In the mode `kAuto` it is a `Transition` too. `Root` calls `OnUseChange` on every widget that the pointer, a press or
the focus enters or leaves, and on those above it, for the view to ask for a frame. All else is decided in `Paint`:
whether the view `IsInUse` or has said that it moved, which its estimated position does not tell, and else one
`RequestPaintAt` for the end of the delay. While it waits and once it is hidden, nothing is painted.

### Long lists

The children of a `ListView` are the rows in view and one more on each side, which is where Tab goes next. It makes and
destroys rows while it is arranged, through `SetChildrenInArrange`, because only then are their heights known. A row
that has the focus is kept out of view too, so that typing into it still works and brings it back.

Rows may have any height, and that of a row that does not exist is unknown. A position is therefore not a distance from
the start of the list but an anchor, the first row in view, and a distance from it. The layout walks from there, row by
row, in both directions. So nothing moves when rows above the view are measured, added or removed, the cost does not
depend on the length of the list, and no coordinate gets so large that a `float` is too coarse for it. Only the position
indicator estimates: it counts the rows that do not exist as average ones, and is exact at both ends.

A drag of that indicator does not go by distances either, but by rows: the top of the view is a row and a part of its
height, taken in proportion from where it was when grabbed to the start of the list above, and to about its end below.
So it does not jump when the drag starts, reaches both ends exactly, and builds only the rows that it shows, however
many there are.

`ListRows::enabled` tells the headings of a list, and the disabled items of a menu, from the rows that can be selected.
The keys look for the nearest one that can. As none leads to a heading above the first of those, the layout that reveals
this row reveals the start of the list before it.

As in a `Scroll`, the offset is applied when painting. Scrolling asks for a layout only when it comes to a row that is
the last one made. A `Reveal` can do so too, so `Root::Paint` arranges once more after it.

Typing in a list whose rows can be selected, and have a text, or in a `Select`, goes through `TypeAhead`
(`src/ui/type_ahead.hpp`), which keeps what was typed and finds the item. Each key asks for the texts from the start of
the search until one matches, and folds them with `FoldForSearch` (`src/text/unicode.hpp`): nothing is kept per item. A
first letter without a match is forgotten and left to the shortcuts of the window.

`For` and `ListView` share `detail::KeyedItems`, which finds out which item is which after a change. This reads the
whole list, so a change costs time in proportion to its length; scrolling does not. The template only keeps the keys and
compares them. Their hashes are in a `detail::PlaceIndex`, which knows no types and is compiled once, in
`src/ui/keyed_rows.cpp`: a `std::unordered_map` would be compiled again for each type of key, in every app.

### Events and focus

A `Root` takes the pointer, key and focus events of its window and hands them to widgets through virtual handlers. Each
call opens a `Batch`, so effects, which may remove widgets, run after the handlers. A handler itself must not destroy
its widget or one above it.

- **Hit testing.** `Widget::HitTest` returns the deepest widget whose bounds contain the point, later children on top,
  and skips the subtrees that `Arrange` computed to lie elsewhere. A widget overrides it to take the pointer from its
  children or, like `Scroll`, to limit them.
- **Hover.** The `Root` remembers where the pointer is and hit tests again on every pointer event and in `Paint`, after
  the layout and before painting. So a widget that moved under a still pointer is found in the same frame. While a popup
  is open nothing in its window is hovered, as a press there only closes it. `AppCore` still tells the `Root` where the
  pointer is, for when the popup has closed.
- **Capture.** A press of the primary button captures the pointer: the pressed widget gets every pointer event until the
  release, and nothing else is hovered. `kLeave`, the window losing the focus, and the widget being detached or calling
  `DropInput` end the press early, which the widget learns as a `kLeave`.
- **Cursor shape.** A widget says what the pointer looks like over it in `cursor()`; its children speak for themselves.
  It is a hand over every `Pressable` that is not disabled, and over the rows of a list or menu that a click chooses. A
  `DragHandle` has the open hand instead, and the closed one while it is held. The `Root` asks the hovered widget, or
  the pressed one for as long as the press lasts, also outside of it, and tells its host when the shape changes. Without
  a pointer it is the default arrow.
- **Focus.** A press focuses the nearest focusable widget at or above the one it is on, and clears the focus if there is
  none. A widget can say in `PressMovesFocus` that a press at a point does neither, and opens no context menu, as the
  scrollbar of a `Scroll` does. Tab and Shift+Tab, without control, alt or super, move it in tree order and wrap. While
  a widget with `takes_tab` has it, those keys go there, and the same with control move the focus. A held Tab that moved
  the focus to such a widget stops there: its repetition is dropped, so that it types nothing. Other keys go to the
  focused widget and then up its ancestors until one handles them.
  An app moves the focus with a `FocusHandle`, a signal that counts the requests. The widget follows it in an effect and
  calls `Widget::TakeFocus`, so a handle may outlive its widget, and the focus of the widget before ends as for Tab.
  A request from behind a layer waits until the next `Paint` for the layer to close: a handler may do both, and which
  effect runs first depends on which widget was made first.
- **Shortcuts.** A press that no widget used is looked up in the shortcuts of the top layer, which its dialog gave to
  `OpenLayer`, or without a layer in those of the window. The key is `KeyEvent::symbol`, and "Enter" for `Key::kEnter`.
  A handler may close the dialog that holds it: what follows from that runs when the batch of the key ends. A popup is
  a window of its own, without any. The repetition of a key that ran one is dropped until the next press, or it would be
  typed into the field that the shortcut focused. `Widget::FinishEdit` ends a composition before the shortcut runs, and
  makes what the app then sets an undo step of its own, as for Enter.
- **Losing the focus.** A widget that is detached, calls `DropInput` or is found not to be `focusable` after a layout
  (a `Scroll` whose content fits again) loses it. The `Root` keeps the ids of the widgets that came before it in tree
  order, so that the next Tab goes to the widget that follows, and Shift+Tab to the one before, even if widgets were
  removed meanwhile. A press forgets the place.
- **Focus ring.** A widget is told to show it after Tab moved the focus, or a `FocusHandle` did and a key came last, until
  the next press; for dialogs see [layers](#layers). While the window has
  no focus, the focused widget is kept and told that it is not focused.
- **Detaching.** `Widget::Remove` and `Widget::SetChildren` are the only ways out of a tree that stays. They call
  `Root::Detach`, which closes the [layers](#layers) that go with it and forgets the
  hovered, pressed and focused widgets that are in what was removed.

`Pressable` (`src/ui/pressable.hpp`) is the base of the widgets that are clicked as a whole. It overrides `HitTest`, so
the pointer is never on a child, handles the press, Space and, if the subclass wants it, Enter, and calls `DropInput`
when disabled. Hover, press and focus change only what is drawn, so it asks for a repaint, and only when the look
differs from the last one. A `Button` is a `Pressable` around a `Text` and, if it has one, an `Icon`, which it centers
together and paints in the disabled color when disabled. A `Clickable` (`src/ui/clickable.cpp`) is one around any child.

`Checkbox` and `Switch` share a `Pressable` (`src/ui/toggle.cpp`): a box or pill, room around it for the focus ring, and
a `Text`. The box is centred on the first line of the label, whose height the `Text` tells by `Widget::line_height`.
Strokes are not moved to pixels, so what goes inside a box is placed in the box as `Painter::Snapped` returns it, which
keeps the tick and the knob in the same place in it at any scale.

`Slider` (`src/ui/slider.cpp`) is a `Pressable` without a click. It drags for as long as the press that started on it
lasts, and writes the signal from the pointer and the keys only: what is painted is the value clamped to the range. A
value of a step is computed from the number of the step, so that no rounding errors add up.

`Segmented` (`src/ui/segmented.cpp`) is one `Pressable` for all of its segments, as it is a single stop of the focus. It
keeps the segment under the pointer and the pressed one, and a click counts only if they are the same.

A `ShortcutField` is a `Pressable` that, while it records, uses every key that reaches it, so that Escape does not also
close a dialog. By `takes_menu_keys` it gets Shift+F10 too, which the `Root` otherwise turns into a request for a menu.
The recording ends when the focus leaves, for whatever reason, and when Tab finds nothing else to go to.

### Reordering

A `DragHandle` is a `Pressable` that turns a press, or Alt with an arrow key, into a `HandleEvent` and hands it to the
widgets above it until one uses it in `Widget::OnHandle`: the `Reorderable` around it (`src/ui/reorder.cpp`). The capture
of the press brings it every move, wherever the pointer is.

The rows of a `Reorderable` stay arranged in the order of the items for the whole drag, and only what is painted moves:
each row has an offset, a `Transition` for each axis. The dragged one takes it from the pointer, again in `Paint`, as a
`Scroll` around the list may move under a still pointer. The others slide by the height of the dragged one once it is
past their middle at rest, which does not move, so nothing flickers. A drop settles all offsets to 0 and calls
`on_move`. If the app then changes the order, the effect remembers where each row was painted, and `OnArrange` starts
the transitions from there: what is seen does not jump, whoever changed the order, and rows that the app does not move
slide back. A drag is given up when rows come, go or change places, as its places are then wrong, but not when only an
item changes. It also ends when the handle loses the focus, without which Escape would not reach it.

While the pointer is held near an edge of a view around the list, `Root::ScrollAtEdge` scrolls that view in each frame,
at the same point as a glide: before the layout, as a view must not move once it is being painted. It has no state but
the time of the last step. `Widget::scrolls_at_edges` says whether there is a drag, so one that ends in any way stops it.
The innermost view that can still show more of the list goes first. None scrolls past the end of the list, where the
dragged row would be lost from view, and then no more frames are drawn.

The dragged row must cover everything, also what clips the list. `Painter::AddOnTop` keeps the offset of the moment and
a function, which the `Root` has called after the tree that the row is in, before the layers above it.

### Layers

A `Dialog` is a widget that takes no room where it stands (it is `transparent()` and has no children). While open, it
owns a second tree, whose top covers the window: it paints the scrim and the panel, is hit only on the panel and what is
in it, and closes the dialog on Escape. `Root` keeps these trees as layers above the content, each arranged in the whole
window and painted bottom to top. The top one has all the input: hit testing, the wheel, keys, Tab order and where focus
was lost. Without a focus, keys go to its top widget, and a press beside its panel is ignored.

A widget may be built before its tree has a `Root`, so the dialog learns of one through `Widget::OnAttach`, which is
called for every widget of a tree that gets a `Root` or is added to one. A layer is closed by `Root::Detach`: a dialog
that closes detaches its layer's tree, and detaching a widget closes the layers that belong to it or to widgets in it,
those in closed layers too. A layer's owner is always in a tree below it. `Root::HasFocusWithin` follows these links, so
a `ListView` keeps a row while the focus is in its dialog.

Opening a layer cancels a press, takes the focus at once and remembers where it was. The next `Paint` focuses the
first focusable widget, after the layout, which decides whether a `Scroll` is one. A key that comes before it does so
earlier, and is not lost. It shows the ring if a key went down last, not a pointer button. Closing the top layer gives
the focus back, or leaves it lost at that place if the widget is gone or cannot take it. A layer closed below another
hands that memory to the one above.

### Painting

The colors are in a `Theme` (`src/ui/theme.hpp`), with a light and a dark one; the sizes are in `style.hpp`. A widget
picks its colors in `Paint`, through `Painter::theme`, and keeps none that depend on it, so `Root::set_theme` only asks
for a repaint. An app names a color of the theme by a `ThemeColor`; a `Text`, an `Icon` or a `Box` keeps that name and
`Resolve` looks it up in `Paint`. A `Text` or an `Icon` without a color from the app takes `Painter::text_color`, which
is the theme's unless the widget around it sets another, as a disabled `Button` does.

`AppCore` derives whether it is dark from `AppOptions::color_scheme` and what `Platform::WatchColorScheme` last said,
which is light until it says anything. That `Computed` is `App::dark`. Another one makes the theme from it,
`AppOptions::background` and `AppOptions::accent`: `WithBackground` moves the colors that lie on the background along
with it, and `WithAccent` derives those that go with an accent, some of them by mixing it with the background. An effect
on that gives each window its theme, and a window that is opened gets it before its first frame.

`Painter` moves both edges of a rectangle to the nearest physical pixel on their own, so that edges stay sharp at a
scale such as 1.25 and rectangles that share an edge still do. It leaves the origins of text to the renderer.

It keeps a stack of clips, each inside the one before, and writes a `SetClip` whenever the top changes. A clip may also
move what is drawn in it, by whole physical pixels, so that boxes and text move together. That offset is taken off after
the edges are rounded, so that a box keeps its size while it scrolls, and a half pixel is rounded the same way on both
sides of zero. `PushOffset` moves without a clip.

`Widget::Paint` leaves out each child that lies wholly outside the clip, or outside the window. Children may reach past
their parent, so what counts is the area that `Arrange` computed for the child and everything below it, which ends at
the bounds of a widget that clips. `TextLayout::GlyphRuns` leaves out the lines of a long text that are outside of the
clip by more than three font sizes, found by binary search, so that a frame costs what it shows.

### Animations and delays

`Painter::now` is one time for the whole frame. A widget that is not where it is going yet calls `RequestPaint` while it
paints, which asks for one more frame once this one was shown. So an animation runs at the speed of the output, stops in
a hidden window, and leaves nothing running when it ends. A widget that waits for a moment, such as a tooltip, asks for
a frame at that time with `RequestPaintAt`, a timer of the event loop. Both take the time from the `RootHost`, so that
tests set the clock.

A value that moves in a fixed time, such as the knob of a `Switch`, is a `Transition` (`src/ui/transition.hpp`). It
starts when the value changes, told by an effect and `Widget::Now`, not at the next paint. So a widget that is not
painted meanwhile is simply at its target later, and a change back in the middle starts from where it is. The first
paint of a widget shows it at its target.

An animated image waits for the time of its next frame in the same way, see [Animations](#animations).

A `ProgressBar` without a value never ends: it asks for the next frame whenever it is painted, and takes the place of
its moving part from the time of the frame. Out of view it is not painted, so it costs nothing.

## The event loop

`Platform::Run` turns one loop on the UI thread. Each turn runs the waiting tasks, then sleeps in `poll` until there is
something from the compositor, a posted task, a clipboard transfer or the session bus, or until the next key repeat, a
timer of `Platform::PostAt` or a timeout of the bus. With nothing pending there is no timeout, so an idle app does not
wake up.

### The system's color scheme

`WatchColorScheme` opens the session bus with sd-bus (`PortalSettings`), subscribes to `SettingChanged` of the desktop
portal's color-scheme, and then asks for its value with `ReadOne`, or `Read` on portals older than that. Everything is
asynchronous: the calls are only queued, and the loop above polls the bus and processes one message a turn. 1 is dark,
everything else light.

While the first answer is missing, windows keep their first `OnConfigure` to themselves (`ConfigureGate`). The handler
is told first, then each waiting window hands its newest metrics to its delegate, so the first frame already has the
right colors. After 100 ms without an answer, from the first turn of the event loop on, the handler is told light, and
a later answer is a change like any other. An unmapped window gets no input, so nothing else waits. Without a bus, or
a portal on it, nothing waits either. Once the bus is lost, the last value stays.

### File dialogs

`App::OpenFile` and `SaveFile` pass the window that was used last to `Platform::ShowFileDialog`. The Wayland platform
first has the compositor name that window (`zxdg_exporter_v2`), so that the desktop can put its dialog over it. Once the
name arrives, or at once without a window or that protocol, a `PortalFileChooser` asks the FileChooser of the desktop
portal, and the event loop drives it until it has a result.

Each dialog has a connection to the session bus of its own, which only exists while it is open. The portal sends the
`Response` to the caller alone, so any that arrives belongs to this dialog, and it can be waited for before the name of
the request is known. Dropping the connection makes the portal close the dialog, which is how one goes with the `App`.
The dialog also fails when the portal leaves the bus or another one takes its place, as no answer would ever come.

## The life of a frame

1. `Window::Invalidate` or a configure from the compositor marks the window dirty. Nothing is drawn while nothing
   changes.
2. On the UI thread, `Window` calls `paint` to fill in a `Frame`, and `PlatformWindow::PrepareCommit` returns a closure
   with the surface state that belongs to this frame.
3. `RenderThread::Submit` queues both. The render thread draws, runs the closure, and presents.
4. The compositor's frame callback reaches `Window::OnFrameDone`, which allows the next frame. Until then changes only
   mark the window dirty, so one frame per window is in flight, and any number of changes become one frame.

Every frame redraws the whole window. Damage tracking is left out until a measurement shows that it pays off.

### Surface state

Wayland applies surface state on `wl_surface.commit`, and `vkQueuePresentKHR` makes that commit. The closure from step 2
therefore runs right before the present. It sends `xdg_surface.ack_configure`, the viewport size and the request for the
next frame callback, all captured when the frame was laid out: a newer configure must not be acked with an older buffer.
The UI thread commits a surface once, without a buffer, when it creates the window.

### Presenting

The present mode is `MAILBOX`. Together with the pacing by frame callbacks, a hidden window never blocks the render
thread. Where only `FIFO` exists, the same pacing keeps it from blocking, because a frame is only drawn after the
previous one was shown.

A swapchain is replaced when the size changes or the driver calls it out of date. The render thread first waits for the
presents of the old one, through present fences, or for an idle queue if the driver has none or a fence times out. The
swapchain then goes into the deletion queue, which destroys it once the timeline semaphore has passed the last frame
that used it. So do the images of an offscreen draw that timed out. Other Vulkan objects are destroyed directly, after a
wait has shown that the GPU is done with them.

## Input

`WindowDelegate` receives pointer, scroll, key and focus events in the types of `src/core/input.hpp`. On Wayland they
come from `WaylandSeat`, which serves the first `wl_seat`, up to version 8. Its events are on the UI thread's default
queue like all others, so the delegates get them in the order the compositor sent them.

- A capability may go and come back at any time. A lost pointer sends `kLeave`, a lost keyboard takes the focus.
- Every window registers its surface with the seat and removes it when destroyed. An event's surface is looked up in
  that list, so a destroyed surface, which arrives as null, matches nothing, and no user data of a surface is trusted.
  A window passes on no input before its first configure, or once its delegate is detached.
- **Pointer.** The events of a `wl_pointer.frame` are delivered together at its end; before version 5 there are no
  frames, and each is delivered at once. While a button is held, Wayland keeps sending the moves outside the window.
- **Scrolling.** A frame makes one `ScrollEvent` with both axes. A wheel scrolls 48 logical pixels per notch, counted by
  `axis_value120` or, before version 8, `axis_discrete`; the axis value it sends as well is ignored. Without notches, as
  from a touchpad, the axis value is the distance. `ScrollEvent::wheel` tells which it was. Shift turns a wheel to the
  side. When fingers leave a touchpad (`axis_stop`), one more event has their velocity over the last 100 ms, taken from
  the times of the events and not from when they are read; it is left out if they rested before.
- **Cursor.** It is undefined on each entry until set, so every `wl_pointer.enter` asks cursor-shape-v1 for the shape of
  the window it enters. `PlatformWindow::SetCursor` is sent at once, with the serial of the latest entry, only for the
  window under the pointer; another window remembers it.
- **Keyboard.** `XkbKeyboard` compiles the keymap the compositor sends, without reading installed files, and turns key
  codes into `Key`s. The modifiers reported are those held, also when the layout used them to pick the symbol, so that
  Shift+Tab is `kTab` with shift. A release is only reported for a key pressed while the window had the focus, and as
  the `Key` of that press, even if a modifier changed meanwhile and the code now means something else.
- **Text.** A press carries the UTF-8 it types, taken from the keymap alone; control characters and keys pressed with
  Ctrl, Alt or Super type nothing, while AltGr is none of these. With such a modifier held, a key whose symbol in the
  active layout is not ASCII becomes the shortcut letter another layout has on it, so that Ctrl+C works with a Russian
  layout active. A Latin layout keeps its own letters. `KeyEvent::symbol` names the pressed key also with such a
  modifier, for a widget that records shortcuts.
- **Key repeat** is the client's job. The seat holds the deadline of the last repeating key pressed, from
  `wl_keyboard.repeat_info` (rate 0 turns it off; before version 4, 25 per second after 600 ms), and the event loop
  sleeps in `poll` no longer than that; without one it has no timeout. The loop dispatches the events that arrived
  before it repeats, so a release that is waiting wins. A stall gives one repeat, not the missed ones. A press of a key
  already held, which is how fcitx5 forwards a repeat, is reported as `repeated` and adds nothing to what is held.
- **Clicks.** The seat numbers the presses of one button that follow each other within 400 ms and 4 logical pixels.
  A window that goes away ends the row, so that a click that closes a popup is no part of a double click.
  Pointer events carry the modifiers only while a window of the app has the keyboard, the only time they are known.

### Clipboard

`WaylandClipboard` copies and pastes text through the seat's `wl_data_device`, made once the seat and the
`wl_data_device_manager` (up to version 3) are both bound. Without them, `SetClipboard` and `RequestPaste` do nothing.

- **Copy.** A `wl_data_source` offers the text as `text/plain;charset=utf-8` and the older names for text, set with the
  serial of the latest key press, button press or keyboard enter. The text is kept until the source is cancelled.
- **Paste.** The best of those types that the selection offers is received through a pipe. More than 1 MiB is cut
  between two code points. While this client owns the selection, it takes its own text, in a later task.
- **Nothing blocks.** The end of a pipe held here is non-blocking; what cannot be written or read at once waits for the
  event loop, which polls those descriptors along with the display. So an idle app, or an owner that never answers,
  causes no wakeups. At most 16 copies wait for their readers; then the oldest is given up.
- **SIGPIPE** from a reader that has gone is blocked around the write and consumed, because a library must not change
  the process's signal handling.
- Offers of a drag over a window are kept only until they can be destroyed, and never accepted.
- **Primary selection.** `ClipboardKind::kPrimary` is the text selected last, which the middle button pastes. It goes
  through zwp_primary_selection_device_v1, with objects of its own, and shares the pipes and the one paste that waits.
  Umbriel ignores the source without a word while its user has turned the middle button off, so this client's own text
  is only pasted once the compositor has said that there is a primary selection. `TextEditBase::OfferSelection` sets it
  when a drag ends and after keys that select, not at every step of a drag, as each makes a new source.

## Images

`DecodeImage` (`src/image/decoder.hpp`) turns the bytes of a file into a `Bitmap`: premultiplied 8-bit RGBA, or only
the alpha as a mask for an icon, without padding between rows. A `Bitmap` never changes and has an id of its own, so
that any thread may read it and it can be a cache key. Decoding is a free function without global state, meant for a
worker thread. The format is told from the content, never from a name.

A request names a box in physical pixels, and whether the image is to fit into it or to cover it. `DecodedSize` turns
that into the size of the bitmap. A PNG, JPEG or WebP is not kept larger than needed: it is halved, rounding up, for as
long as both sides stay at least as long as shown, and never enlarged. Halving averages premultiplied pixels. libjpeg
does up to three halvings while it decodes. A JPEG is turned as its EXIF orientation says. An animated WebP is drawn as
its first frame on the canvas. What the decoders share is in `src/image/raster.hpp`.

GIF is decoded by mimikit itself (`src/image/gif_decoder.hpp`), its blocks and its LZW. `GifReader` draws one image
after another onto the logical screen, which starts transparent, and clips each to it. Every read is checked against the
end of the data, and an index beyond the color table is transparent. Of an image that is not interlaced only the rows
down to the bottom of the screen are decompressed, as an image may be far larger than the screen.

The input is untrusted. The size in the header is checked against the [limits](known-issues.md#images) before anything
is allocated for the pixels, a warning of libjpeg is an error, as that is all a truncated file gets, and
`ReadImageFile` reads only regular files.

### Animations

`CreateAnimation` (`src/image/animation.hpp`) makes an `AnimationDecoder` for a GIF or a WebP, whose `Next` returns one
frame and its duration at a time, in the size asked for at that call. It never holds all frames: beside the compressed
bytes it keeps, for a GIF, the canvas, the color indices and the compressed data of an image, and the area that is to be
restored, and for a WebP the two canvases of libwebpdemux. It has no lock: one thread at a time uses it, such as one
worker job after another. The formats compose their canvas behind a `FrameSource` (`src/image/frame_source.hpp`):
`GifReader`, which clears or restores the area of an image as it says, saving only that area and only while it must, and
for WebP libwebpdemux. The decoder around it counts the passes, turns durations of 10 ms or less into 100 ms as browsers
do, and reduces each frame as `DecodeImage` does. A GIF repeats its loop count of times after the first one, a WebP
plays its count; 0 is for ever. An error in a frame ends the animation. `DecodedImage::animated` says whether there is
more than one frame to show.

`ImageState` keeps whether its image is animated. Each `Image` of such a source then has an `AnimationPlayer`
(`src/image/animation_player.hpp`) of its own, which knows no widget: it is given the time, the request and a way to run
a job, and returns the frame to show and when to ask again. It holds that frame and the next one. The decoder moves into
a job and back, so there is at most one job for a player and no lock; the first job reads the file and makes the
decoder. A job holds its player weakly, and does nothing once that is gone.

- The player only acts when the widget is painted. A frame that is due takes the place of the one before, one at a
  time, and a job for the one after it starts, in the size asked for now. It counts from when it was due, or from now if
  it is later than its whole duration, so an animation that was not seen goes on from where it was.
- While the frame is not due, a timer is set with `RequestPaintAt`. One that is due but not decoded leaves the old one;
  only then does the job's end ask for a paint. So an animation that is scrolled out of view or in a hidden window
  starts no jobs, timers or frames.
- Until the first frame is there, the widget shows the still image that it has, if any, and asks the `ImageState` for
  none, unless the player gives up without a frame. Once there is one, it lets go of the still image. At the end of the
  animation, or at an error, the last frame stays and the decoder is freed. An error is not one of the source, which is
  not `failed`.

### Sources

The copies of an `ImageSource` share a `detail::ImageState`, which belongs to the UI thread. A widget asks it with
`Request` for a size in pixels, as a color image or a mask. If the bitmap is not there, the state makes one
`detail::Job` for it, however often it is asked meanwhile, and the widget gives it to the workers. The job holds the
path or the bytes itself and only a weak pointer to the state, which it uses after it has run, back on the UI thread.
Then the state's signal changes, so that an effect that asked runs again.

- A color bitmap belongs to the widgets that show it, and the state only keeps a weak pointer for each size. Once the
  natural size is known, a request is answered by any bitmap of the size that it would be decoded at.
- A widget that waits holds a `Ticket`, which gets the bitmap when it arrives, until the widget asks again. A job whose
  ticket is gone returns at once, so rows that were scrolled past do not hold up those in view.
- Meanwhile a request is answered with the largest bitmap there is of the image, if any.
- A mask is small and stays with the state.
- A failure is remembered for the source and not tried again.

An SVG is drawn by lunasvg at exactly the size that is shown, in its own shape. lunasvg trusts its input, so `GuardSvg`
(`src/image/svg_guard.hpp`) reads the document first:

- `<image>`, `<text>` and `<pattern>` are renamed, so that lunasvg skips them. It opens whatever file an `<image>`
  names, also a pipe, which it then waits for; it loads every installed font for the first `<text>`; and a large
  `<pattern>` makes it crash.
- References (`href="#..."`, `url(#...)`) may not form a cycle, and counting what they point to as copied, the document
  may be 256 elements deep and hold 250,000, or lunasvg's recursion and memory are unbounded.
- An unterminated CSS comment is refused, as lunasvg can loop on it forever, and so are comments that take it too long
  to remove: it goes through the whole text again for each one.

### Widgets

A widget hands a job to the workers with `Widget::RunJob`, which goes through the `Root` to its `RootHost`, and in an
app to the `WorkerPool`.

`Image` and `Icon` (`src/ui/image.cpp`) ask their source only while they are painted, so what is scrolled out of view
decodes nothing. Both follow the source with two effects (`SourceWidget`). The first one follows the `Prop` and puts
the source into a signal; the second one follows that signal and the source's own, and asks for a layout or a frame.
With one effect for both, a function that makes a new source would be called for each finished job, and so decode for
ever. `Paint` asks untracked.

- `Image` asks for the physical size of its bounds, to fit or to cover them, and keeps the bitmap it has until the new
  one is there, stretched. A size that differs from the last one asked for is only asked for once it has stayed the
  same for 150 ms, with a frame requested for then: a resize would else draw an SVG again for each of its frames.
- An `Image` without a size is 0 x 0 until its source knows its own, but must be painted to learn it. So culling goes by
  `Widget::DrawnArea`, which is the bounds, and a pixel of them for such an image. Its first job only reads the size,
  without decoding, and the layout then says which images are in view and how large.
- An `Image` of an animated source [plays it](#animations), with the size it would ask the source for.
- `Icon` asks for a mask of the physical pixels that its square covers, at once, as that only changes with the scale.
  The mask is placed on whole pixels in the middle of the square. It plays nothing.

## Input methods

`TextInputState` decides what a `zwp_text_input_v3` is told and when, and collects its events. It knows no Wayland, so
the unit tests replay the event sequences of real input methods against it. It follows the
[rules in design.md](design.md#rules-for-the-wayland-backend); this is how:

- **One report per event.** The focused text field only notes that something changed. `Flush`, at the end of each event
  and task, compares the state with the last report and sends all of it, or nothing. So a key and what the app does in
  response make one commit. A needless commit would make the serial of the next `done` old, and a done with an old
  serial must not be answered: its edit is then only reported after the next one, or after a change by the user.
- **Two commits for another field.** `disable` goes out on its own before the new `enable`, or the input method would
  carry its composition over. A `done` from before that `enable` was meant for the old field and is dropped.
  The same resets the input method when a click or the app ends a composition, and after an `enter` if the last window
  was left enabled.
- **Where it is flushed.** `WaylandSeat` flushes after every input event that it delivers, `WaylandTextInput`, the
  protocol object that all windows share, after every `done`, and the event loop after every posted task and after
  the clipboard transfers, which deliver pasted text. `PrepareCommit` flushes once more, because layout or scrolling
  may have moved the caret while painting. That comes before the frame is committed, with which version 2 of the
  protocol applies the cursor rectangle.
- **Leaving.** When the input method or the focus goes away, the preedit stays as text where it is.

The focused widget hands out its `TextInputClient`, which only reads. `Root` passes it down to the `PlatformWindow`, and
takes it back before the widget can go away. Edits, and the text of a paste, come up through `WindowDelegate` like keys,
so the `Root` runs them in a `Batch` of its own: effects of the app, which may remove the field, run after the field has
returned. `RequestPaste` never waits, and its answer is dropped if the focus has moved meanwhile.

## Popups

A popup is a `PlatformWindow` like a toplevel. On Wayland both are `WaylandWindow`, with the surface, the scale, the
frames and the input shared, and either an `xdg_toplevel` or an `xdg_popup` as its role.

- **Place.** An `xdg_positioner` puts it below the anchor, starting at its left edge, and lets the compositor flip it
  above, slide it sideways or make it less high. The anchor is rounded out to whole pixels and cut to the parent. The
  compositor says the size; where the popup ends up is not read.
- **Moving.** `PlatformWindow::Reposition` sends `xdg_popup.reposition` with a new positioner, which asks for the size
  wanted at first and tells the parent's size, as the anchor belongs to the frame that the parent is about to draw. The
  compositor answers with a configure, which the next frame of the popup acks, whether or not anything changed. This
  needs version 3 of `xdg_wm_base`.
- **Grab.** `xdg_popup.grab` carries the serial of the latest key or button press, which compositors check, and is sent
  before the first commit. It gives the popup the keyboard. Compositors end the app over a grab that is not on top, so a
  popup only grabs from a toplevel while no popup has the grab, or from the popup that has it. Otherwise, and without a
  press or a seat, it opens without one.
- **Closing.** `popup_done` calls `OnCloseRequested`. The app still destroys the popup.
- **Order.** Popups are destroyed topmost first and before their parent. Posted tasks, which destroy them, run in order,
  and what each owns goes before the next one runs.
- **Scale.** A popup starts with its parent's scale until the compositor sends its own, so that its first frame is
  likely to have the right one.

Above the platform, a popup is a `Window` with a `Root` of its own, so it is laid out, painted and drawn like any
other. A widget opens one with `Widget::OpenPopup`, through its `Root` and the `RootHost`, and `AppCore` keeps it in
the list of windows as the popup of its window. There is one popup at most. A new one is refused until the closed one
is destroyed, which the render thread has to agree to first, because it could not have the grab before.

While a window has a popup, `AppCore` sends the keys of the window to the popup, as some compositors leave the keyboard
where it is. They leave the input method there too, so the `Root` of the window offers it no text field until the popup
is closed, or it would write what is typed to go to an item into the field. A press in the window closes the popup and
does nothing else. The wheel scrolls the window as usual. A press in another window of the app closes the popup too, and
is used there. The `Root` of the window closes it when its widget goes and when a layer opens.

The popup is anchored to what is seen of its widget, or of a part of it that the widget names: that, cut by the window
and by every ancestor that clips its children. The whole bounds of a widget that is partly scrolled away would put the
popup away from it. `Root::Paint` moves the popup when that part has changed, and closes it when nothing is left of it
or the popup cannot be moved. A widget whose popup was closed without its asking, also by its own `DropInput`, is told
through `OnPopupClosed`.

The content of a popup may live a moment longer than its widget, and so must not refer to it. That of a `Select` shares
only signals with it: the items, the choice, and whether the popup is open. It is a `ListView` in which the row under
the pointer is the selected one and a release chooses (`src/ui/list_view.hpp`), in a `PopupPanel`.

### Context menus

A press of the secondary button, after it has moved the focus, or the Menu key or Shift+F10, makes the `Root` call
`Widget::OnContextMenu` on the widget under the pointer or with the focus, and then on its ancestors until one opens a
menu. A key that opens none is handled like any other. The `ContextRequest` says where the menu belongs: at the pointer,
at the caret of a text field, or at the widget. One that clips its children, such as a `Scroll`, can be as large as the
screen, with no room beside it, so there it is at a corner of what is seen. A `ListView` that gets a request of its own
passes it to a row: it selects the row at the pointer and asks from the widget there up, or scrolls to the selected row,
arranging at once, and asks the row and what only wraps its content. A menu around the list then opens at that row too.

A widget with a menu is a `MenuOwner` (`src/ui/context_menu.hpp`). The menu is the same kind of list as in a `Select`,
with a row for each item and for each separator; `detail::ListRows::enabled` keeps the pointer, the keys and typing away
from disabled ones. It holds copies of the labels and icons, and two signals of this opening: which item was chosen, and
whether the menu is open. An effect of the `MenuOwner` follows the latter, closes the popup and runs the `on_click` of
the choice, as the last thing it does, because that may destroy the widget and with it the effect.

A `MenuButton` is a `MenuOwner` around one button that looks and is clicked like a `Button` (`src/ui/button.hpp`): it
opens the menu below itself, and draws the button pressed while the menu is open. A press on it then only closes the
popup, as any press in the window does. The `MenuOwner` calls `DropInput` when disabled, which closes the menu.

`ContextMenu`, `MenuButton`, `Tooltip` and the greyed row of a menu wrap one child that layout cannot tell from them
(`OneChild`, `src/ui/one_child.hpp`).

### Tooltips

A tooltip is not a popup, of which there is only one at a time, but drawn by the `Root` above everything else. It takes
no part in layout, hit testing or focus. The widget of a `Tooltip` only has the text, in `Widget::tooltip`; the `Root`
looks for the nearest one at or above the widget under the pointer. A widget that takes the pointer from what is in it,
as a `ListView` does from rows with nothing to focus, says what is there in `Widget::Beneath`.

The delay starts when the pointer comes onto such a widget, and again with every move on it. A timer cannot be taken
back, so there is one at a time: `Paint` decides whether it is time, and if the pointer moved meanwhile, asks for
another one. So a resting pointer wakes the window at most twice, and a shown tooltip not at all. A press, key or wheel
dismisses it until the pointer is over the tooltip of another widget or of none, which `UpdateHover` notices, also when
a popup or a dialog opens or a widget moves away.

## Closing a window

`~Window` does not wait for the GPU:

1. It detaches the delegate, so that no event reaches the dead `Window`.
2. The render thread drops the window's queued frames and destroys its target.
3. It posts the `PlatformWindow` to the UI thread, which destroys it. Only now does the window disappear.

This needs a fixed order of lifetimes: **the platform outlives the render thread, which outlives every `Window`**. A
task given to `Post` must not own a `Window`, because tasks that are still waiting are dropped with the platform, after
the render thread is gone.

## Drawing

`Frame` is one list of items, rounded rectangles, strokes, glyph runs and [pictures](#pictures), back to front, in
logical pixels, so that a box can cover text. The renderer scales them to physical pixels and draws neighbouring quads
of one kind (rectangles, strokes, coverage glyphs, color glyphs, pictures of one bitmap) with one instanced call. Colors
are blended in sRGB space, as browsers do, with premultiplied alpha.

For rectangles, each corner of which has a radius of its own, the fragment shader computes the distance to the rounded
outline, which gives antialiased edges at any scale. A rectangle may have a second color for its bottom or its right
side, and the shader then goes evenly from the fill to it, between the premultiplied colors. One with a `blur` is a
shadow: its edge fades by that distance instead, which costs one quad and no blur pass. A stroke is a straight line with
round ends, for ticks and arrows that would otherwise need a font that has them. Its quad is turned along the line, and
the fragment shader computes the distance to the segment. It has a pipeline of its own, so that rectangles pay nothing
for it. `Painter` scrolls its ends without moving them to pixels, which keeps its direction. A glyph is a quad of the
size of its bitmap on whole pixels, so each fragment reads one texel of the atlas. Its x is rounded to a quarter of a
pixel, which picks one of four rasterizations; its baseline to a whole pixel. Glyphs far outside the frame are not
rasterized.

### Clipping

A `SetClip` item limits what follows it. The renderer rounds each edge of the clip to the nearest physical pixel on its
own, so that two clips that share an edge neither overlap nor leave a gap, and limits it to the frame. Each batch has
that rectangle as its scissor, so a new batch starts only where something is drawn under another clip than the batch
before. What lies wholly outside the clip is left out of the batches, a glyph far outside it is not rasterized, and a
picture outside it is not uploaded.

### Rasterizing

`GlyphRasterizer` turns a glyph into pixels with FreeType: 8-bit coverage without hinting or LCD filtering, shifted by a
quarter-pixel subpixel position, or premultiplied RGBA for color glyphs. Fonts that only have bitmaps, such as Noto
Color Emoji, are scaled from the nearest strike by averaging areas, and have no subpixel positions. A face stays open,
and its file mapped, for the life of the renderer.

### The glyph atlas

The renderer has one atlas for all its windows: an 8-bit image for coverage and an RGBA one for color glyphs. Both are
made for the first glyph of their kind, so that an app without text pays nothing. A glyph is kept by face, glyph id,
size in 1/64 of a physical pixel and subpixel position, and packed into horizontal shelves. A glyph that cannot be
rasterized is remembered too, and left out. The coverage image also holds [masks](#pictures), kept by the bitmap's id in
a map of their own, so that no id can be taken for a glyph.

An image starts at 512x512 and doubles when it is full, up to 4096x4096, where it is emptied instead. Either way a new
image with its own descriptor set takes its place, and the frame being built starts over, so that nothing it needs is
lost. The old image goes into the deletion queue, because frames in flight still sample it.

New glyphs are copied through a staging buffer of the frame's slot, in the frame's command buffer before it draws. They
only go to texels that were never used since the image was made. A copy stays pending until its commands are submitted,
because a frame can be prepared and then not drawn, when the swapchain is out of date.

### Pictures

A `Picture` stretches a `Bitmap` over a rectangle on whole physical pixels. It is drawn in one of two ways:

- A mask that has exactly the size of its rectangle, as an icon normally has, goes into the coverage image of the glyph
  atlas and is drawn as a glyph, tinted with the color, so that it batches with text. No side of it may be longer than a
  glyph's (`kMaxGlyphSide`, 1024).
- Everything else has a texture of its own in `TextureCache`, one for each bitmap, shared by all windows, and is sampled
  with linear filtering, clamped to the edge: color images, and masks of another size, as until the mask for a new scale
  is decoded. A color image of exactly the size of its rectangle comes out pixel for pixel. There are no mipmaps,
  because the UI hands over bitmaps [at most about twice the size shown](#images). A mask is tinted with the color, a
  color image only faded by its alpha.

A `Picture` with a `RoundedClip` is cut off at the rounded rectangle of that, which is on whole pixels too: the fragment
shader takes the coverage from the same signed distance as for [rectangles](#drawing). `Image` gives it what is seen of
its picture, the intersection with its bounds, so that the corners stay round however the picture is fitted. The atlas
has no corners, so a mask with them has a texture.

The cache holds a `weak_ptr` to each bitmap. When a frame is prepared, the textures of the bitmaps that nobody else
holds any more go into the deletion queue, as frames in flight still sample them. Each texture is one image with a
descriptor pool of its own, and its pixels are copied through a staging buffer of its own, made with it, which is freed
after the upload. So a large picture does not leave a large buffer behind, and every allocation that can fail happens
before the frame is recorded: a picture whose texture cannot be made, because it is larger than the device's largest
image or memory has run out, is left out of the frame, and the next frame tries again. As with glyphs, a copy stays
pending until its commands are submitted. Nothing of this is made for an app without such pictures.

## Fonts

`FontProvider` turns a family, weight and slant into a `FontFace`, and finds another face for characters the first one
lacks. Only SFNT files (TrueType, OpenType) are used: HarfBuzz reads no others.
The fontconfig implementation maps each font file once, and hands out one `FontFace` per file, face index and
variations, so that the id of a face can be a cache key. It keeps the fonts sorted for each query, because sorting all
installed fonts takes too long to repeat, and caches its answers, including "no font has this". Only the answers for
clusters are bounded, since any text can ask for new ones.

A variable font is used through its named instances where one has the weight asked for, and with its axes set otherwise.
For emoji the provider looks for color fonts first; for text, for fonts without color, so that a character with both
presentations gets the one asked for.

## Shaping

`Shaper` belongs to the UI thread. It takes one bidi paragraph at a time, as UTF-8 decoded to code points that remember
their byte offsets, so that every glyph names the byte where its HarfBuzz cluster starts. Invalid bytes become U+FFFD.

1. FriBidi gives each code point a level, and the paragraph its direction from the first letter that has one.
2. Each code point gets a script. Punctuation, spaces and marks take that of the text before them, and a closing
   bracket that of its opening one.
3. A font is picked for each grapheme cluster, never inside one: the matched font if it has the characters, otherwise a
   fallback. Emoji presentation, from U+FE0F, a skin tone or the Unicode default, asks for the emoji font first.
4. Neighbours with the same level, script and font form an item.

A line is cut from those items, reordered (rules L1 and L2 of the bidi algorithm), and shaped by HarfBuzz with its own
OpenType functions, in font units, then scaled: there is no hinting, so layout does not depend on the display scale.
HarfBuzz may merge or split the clusters it reports differently from libunibreak's grapheme clusters, so a caret must
not assume that each grapheme cluster starts a glyph cluster.

### Lines

Layout has two steps, so that asking for another width is cheap. `PreparedText` depends on the text and its style only.
It makes each newline start a paragraph, itemizes and shapes each paragraph item by item, and keeps the positions of its
code points and its break opportunities (UAX 14, libunibreak). From these come its natural and minimum widths.

`PreparedText::Wrap` fills each line up to the last break opportunity that fits. Spaces at the end of a line hang: they
are on it but do not count to its width. A word wider than the line breaks between grapheme clusters. An item that is
whole on a line keeps its glyphs; one that a break cuts is shaped again, so no glyph chosen for its neighbour survives
the break, and a line that came out wider than estimated gives up its last word. A line is as high as the tallest font
on it, and an empty one as the matched font. `TextLayout::Create` does both steps for text that is laid out once.

`Wrap` also takes a limit of lines. It breaks no paragraph further than the lines left, and if text remains, the last
line is filled anew from where it starts: with as many grapheme clusters as fit before a U+2026, without the spaces at
their end, or with none. The ellipsis is shaped once, when first needed, in the matched font or a fallback, and put at
the end of the line in the direction of the paragraph, which is where the bidi algorithm would reorder it to. It shows
no bytes of the text, so carets and selections end where the text is cut.

A layout maps byte offsets to caret positions (`CaretX`), points to offsets (`OffsetAt`) and ranges to the stretches
they cover (`SelectionSpans`). Each line keeps one bit per byte that marks its grapheme boundaries, which is all that a
label without a caret pays; where each cluster stands is worked out from the glyphs on every call. The advance of a
HarfBuzz cluster is shared evenly among the grapheme clusters in it, as in a ligature, and a grapheme cluster that spans
several glyph clusters or runs covers all of their parts.

Color is not part of a layout: `GlyphRuns` takes it, so a change of color shapes nothing again.

### Documents

An editor of several paragraphs would prepare and wrap the whole text on every key. `DocumentLayout` keeps a
`PreparedText` and a `TextLayout` for each paragraph instead, separated by `'\n'`. `Update` takes the whole new text,
keeps the paragraphs that the old and the new one have in common at the start and at the end, and prepares only those
between. Another width wraps every paragraph again without preparing any, and another style prepares them all. If
preparing fails, the layout stays as it was.

Each paragraph knows its own lines relative to itself, so an edit only moves the byte offset, top and first line of the
paragraphs, in one pass, and touches no glyph. Offsets, lines and positions are found by binary search. The result is
what one `TextLayout` of the whole text would give: paragraphs follow each other by the gap of their last line.

An offset where a line wraps is both the end of a line and the start of the next. Callers say which with an `Affinity`,
and get it back from a point: a click right of a wrapped line stays on that line. A selection shows a selected line
break, also of an empty line, as a stub a third of the line's height wide.

## Editing text

`TextEditor` holds the document, the selection, the preedit of an input method and the undo history. It knows no fonts
and no widgets, so tests drive it directly. Whatever goes in is cleaned first, so the document is always valid UTF-8
without control characters. Its `LineMode`, chosen at construction, says what becomes of a line break: a space in a
document of one line, `'\n'` in one of several. A preedit is one line in both. Offsets are bytes between code points; the
caret moves and deletes by grapheme clusters or words (UAX 29, libunibreak), in the order of the text. A `'\n'` always
is a boundary of both, so the editor only analyses the paragraph that a motion starts in, and the ones it crosses into.
Moving by lines on the screen is not its business, as it knows no layout.

`ApplyEdit` takes everything an input method wants at once and does it in the order of the protocol. The preedit is kept
apart from the document. Any other change ends the composition first, and makes the preedit part of the document where
it was; only text set by the app and an edit from the input method drop it.

An undo step is one replaced piece of text. A change that touches the last step is merged into it, so typing is undone
word by word and line by line, and a correction by the input method, whether it deletes surrounding text or forwards
Backspace, is undone with its word. Moving the caret, pasting, deleting a selection and text set by the app are the
breaks between steps. An edit is never split.

## Errors

Everything that can fail returns `std::expected<T, Error>`. Failures on the render thread, such as a renderer that
cannot start, reach the window's `on_error` on the UI thread. `Platform::Run` returns an error when the connection to
the compositor is lost.

A glyph or picture that the renderer leaves out fails nothing. It adds a message to the `Warnings` of its `Device`, which
keeps each one only the first time, as most causes come back in every frame. The render thread takes the new ones after
each frame and posts them to `AppOptions::on_warning`. Each different message is remembered for the life of the
renderer.
