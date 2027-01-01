# Known issues

What is missing, and what does not work as one might expect. Remove an entry when it is fixed. Small quirks that hardly
anybody notices do not belong here; a comment in the code is enough.

## Missing features

In no order.

| Area | Missing |
|---|---|
| Input | Touch, pen |
| Desktop | Dragging anything but files into a window, or out of one, a clipboard for more than text, icon themes |
| Layout | Space shared out between the children of a `Row` (put a `Grow` in between), aligning them by the baseline of their text |
| Look | The opacity of a part (a `Fade` only shows or hides one), an icon that turns, a part that slides in |
| Menus | Submenus, menu bars, a second line for a `MenuItem` |
| Lists | Reordering in a `ListView`, scrolling a `ListView` or a `TextArea` to the side |
| Text | Tab stops, synthetic bold and italic, pictures between the letters of a `RichText`, the language of a text, COLRv1 and SVG color glyphs |
| Fullscreen | Choosing the screen |
| Images | AVIF, APNG, color profiles, pausing an animation, telling the app the size of a picture or that it could not be decoded |
| Video | Planar frames (NV12, YUV), zero-copy (DMABUF), reusing one texture per stream, hardware decoding, audio |

## Windows and desktop

- **A title bar that mimikit draws has no shadow**, and the window has no round corners.
- **The buttons of that title bar are always at the right**, whatever order and side the settings of the desktop say.
- **An app cannot put widgets into that title bar.**
- **A window that is too small after a change of `AppOptions::zoom` only grows if the compositor lets it choose its
  size.** Umbriel calls floating windows tiled too, and there it stays as it is until the user resizes it. One that is
  not `WindowOptions::resizable` also stays too large.
- **A window with that title bar takes 5 pixels at its edges for resizing**, also from a scrollbar.
- **The buttons of that title bar cannot be reached with Tab**, as the shortcuts of the desktop do the same.
- **Blurry on compositors without fractional-scale-v1 and viewporter**: the scale is then 1.
- **No cursor is set on compositors without cursor-shape-v1.** Over a window the pointer keeps whatever image it had,
  also over a text field or an edge that resizes. `WindowOptions::hide_idle_pointer` does nothing there, as the pointer
  could not be shown again.
- **The clipboard is lost when the app exits**, unless a clipboard manager keeps it. A paste is cut at 1 MiB.
- **A copy that the compositor refuses may still be what the app itself pastes.** It refuses one that the app makes
  on its own, without new input, after another program has copied. The app notices once the clipboard changes or
  its window gets the focus again, not while the window keeps it.
- **Destroying the `App` waits for running jobs** while its windows stay on screen, frozen. A long job needs a flag that
  ends it.
- **A window that was closed last stays on screen** until the `App` is destroyed or `Run` runs again, unless
  `AppOptions::quit_with_last_window` is false.
- **An open file dialog does not block the windows**, and the app cannot close it.
- **A `DropArea` gets no files from an app in a sandbox** that hands them over through the portal (Flatpak), and nothing
  scrolls while files are dragged.
- **An app is not told whether `WindowHandle::Activate` worked**, as compositors do not say.
- **`WindowOptions::fullscreen` and `maximized` stay true if the compositor ignores the request without a word**, until
  it next says something of the window, such as when the focus changes. The protocol demands an answer, so nothing waits
  for it.
- **A `Timer` that was cancelled still wakes the app once at its time**, to do nothing. An app that starts a new one for
  each key wakes as often. Taking it out of the event loop needs a way to do so in each platform.
- **A color scheme or a choice for less motion that changes after the session bus was lost is not noticed.**

## Text

- **The size of a `Text` cannot follow a signal.** For a setting that changes it, use a `RichText`, whose parts can, or
  build the texts again, in a `For` with the size as its one item and key. That loses what they had, such as a selection.
- **A `TextField` and a `TextArea` have no line height, indent or direction of their own**, unlike a `Text`.
- **Letters do not join across a change of font or size** in a `RichText`, as in the middle of an Arabic word.
- **Every change of a `TextField` lays out the whole text**: 2 ms with 10,000 bytes, 0.2 s with 1 MiB (release build).
- **A `TextArea` lays out the changed paragraph as a whole**, so one huge paragraph is as slow as a `TextField`.
- **A `TextArea` takes about 80 times the memory of its text**, 82 MiB for 1 MiB.
- **Left and Right follow the order of the text**, not of the screen, in right-to-left text.
- **A search in a list ignores case only in Latin, Greek and basic Cyrillic**, and diacritics only in Latin.
- **Fonts that are installed while the app runs are not noticed.** PCF, BDF, Type 1 and WOFF fonts are not used.
- **A font file that is overwritten in place crashes the app** (`SIGBUS`), as it is mapped. Package managers replace
  files instead, which is safe.
- **A dead key or Compose shows nothing** until the keys after it make a letter, without an input method.

## Selectable text

- **Tabs show and are copied as spaces**, and other control characters are left out, as in a `TextField`.
- **A drag in a `SelectionArea` must start on a text**, not in the space between two.
- **A selection over the rows of a `ListView` is limited to those in view**: a drag does not scroll the list, and
  nothing is selected if a row between its ends is not in view. The row that had the focus before counts too, so Ctrl+A
  may do nothing right after a click. Put a short list in a `Scroll` with a `For` instead.
- **Selecting with the keys from one text into the next does not scroll there.**
- **The cells of a `Row` are copied on a line each**, like all texts in a `SelectionArea`.
- **The color behind selected text goes by the `Box` around it**, and by the middle of its gradient. Not by an `Image`
  below it in a `Stack`, nor by the fills of a `Clickable`. The letters can be read there too, but the color may show
  little beside what is below.
- **A copy is plain text**, also from a `RichText`.
- **A link that has the keyboard focus does not show where it leads**, only one under the pointer. Its context menu
  copies it.
- **It cannot be selected with the keyboard alone**, as Tab passes it over, unless it has links.
- **It cannot be selected inside what takes the pointer as a whole**, such as a `Button`, a `Clickable`, a
  `Link` or a menu.
- **In a `ListView` row, selectable text takes the presses on it.** A press does not select the row and a double click
  does not activate it, and a right press opens the menu of the text in place of that of the row.

## Input methods

- **An on-screen keyboard may not open for a `TextField` with `digits_only`**, as the field turns no input method on.
- **Actions, languages and preedit styles of text-input-v3 version 2 are ignored.** A preedit is always underlined.
- **No input method composes in a `ListView` or a `Select`.** Typing plain letters finds Vietnamese words all the same.

## Accessibility

- **A `Text` beside a control does not name it.** Give the control an `accessible_name`.
- **Changes of a text are only told of the node with the focus**, and what is typed within 50 ms as one piece.
- **Assistive technology can only use the clipboard while the window has the focus**, as Wayland gives it to no other.
- **A `Table` is not told as a table**: its cells are read one after another, without their row and column.
- **No colors or fonts of a text are told**, and scrolling to a part of a text, or
  to a link in it, only shows its node.
- **A sentence ends wherever a space follows `.`, `!` or `?`**, so "Dr. No" counts as two.
- **Every text in a row is part of its name**, also what is only decoration, such as the initials in an avatar. Neither
  a row nor a text can say otherwise.
- **Positions on the screen are those in the window**, as Wayland does not tell where a window is. Tools that point at
  something, such as a magnifier, miss it unless the window is in the corner.
- **No event tells that something moved** (`BoundsChanged`). A client that asks gets the right place.
- **A very long `Text` is copied each time the tree is read**, as it is a name too: 0.4 ms with 100 kB, 4 ms with 1 MB
  (release), only while assistive technology runs.
- **Clients read one object at a time**, as there is no `org.a11y.atspi.Cache`. libatspi and Orca do without it.

## Contrast and size

Where mimikit falls short of [the standard](design.md#look-and-accessibility):

- **The accent of an app is taken as it is**, also if it hardly shows on the background.
- **A field with `FieldFrame::kOnFocus` hardly stands out without the focus**, as it only has a faint background. In a
  form, use the default.
- **An `AppOptions::background` far from that of the scheme can make text hard to read**, as its color does not follow.
  Give `AppOptions::text` with it.
- **The text does not follow `AppOptions::sidebar`.** With one far from the background, such as a dark one beside light
  content, give `AppOptions::sidebar_text`; without it, frames and the focus ring may not show there either.
- **Single colors of an app are taken as they are**, such as `AppOptions::selected_row`, also if text is hard to read on
  them.
- **The text of an app is taken as it is**, also if it hardly shows on the background, and all other text is then no
  easier to read.
- **A `Color` of the app stays the same in a selected row with the accent color**, while the colors of the theme
  change to those that show on the accent. A text without a color can be hard to read there on a `Box` with a `Color`:
  give both one.
- **`RowStyle::kPale` tells the selected row by a pale color only**, with little contrast to the others. Use it where
  something else shows the selection too.
- **The focus ring of a `ListView` hardly shows along its selected row**, as both have the accent color.
- **The scrollbar of a `Scroll` is faint over a selected row** of a `ListView` in it. That of the list itself is not.
- **In a `ListView` in a selected row, the bar of the inner selected row can lie behind its text**, unless the rows have
  16 pixels of padding at the left.
- **A `Reorderable` needs a drag or the keys.** Give each row a menu to move it with single clicks.
- **A `Tooltip` goes away when the pointer moves onto it.**

## Layout and drawing

- **A `Scroll` in a `Column` must be wrapped in `Grow`**, or it is as high as its content.
- **A cell of a `Table` cannot cover several rows**, and its rows cannot come and go.
- **A long word makes a `Row` too wide**, such as a path. Use `max_lines` to cut it with an ellipsis.
- **Rows that shrink inside each other are slow to measure**: each level doubles the work. 2 or 3 levels are fine, 12
  are not.
- **Of two boxes in each other that `clip`, only the inner one cuts at round corners.** The edges of both cut.
- **A scrollbar takes the pointer from the content under it**, on a strip 12 pixels wide, or 24 beside its indicator.

## Lists, menus and dialogs

- **A `Scroll` around a `ListView` does not follow the selected row.** The arrow keys scroll only the list, so the row can
  be out of the view of the `Scroll`.
- **The scrollbar of a `ListView` is an estimate** if its rows have different heights.
- **`on_near_end` of a `ListView` can repeat by itself while loading fails**, if what the app shows meanwhile takes more
  than a third of the height of the list. The list cannot tell that from the user going away and back. Keep it small, or
  stop after a failure.
- **A row of a `ListView` loses its state when it leaves the view.** Keep that in signals of the app. This also closes a
  dialog that belongs to the row.
- **The rows of a `Reorderable` all exist**, as in a `For`, and cannot be dragged to another list.
- **Swiping a row of a `ListView` with the pointer selects it**, as the press before the drag does, also where several
  rows can be selected: then only that row is. A touchpad does not.
- **A drag over the rows of a `ListView` does not select them**: there is no rubber band.
- **Assistive technology sees only the rows of a `ListView` that exist.** It counts and lists the selected ones among
  those, not all that are selected.
- **A `Swipeable` that leaves the view of a `ListView` is closed when it comes back.** A `ContextMenu` in a `Swipeable`
  does not open by the keys of a `ListView`; put it around it.
- **The open list of a `Select` keeps its height** when items are added to it. Those that do not fit are reached by
  scrolling.
- **A removed row disappears at once**: the rows below it do not slide up.
- **A dialog cannot be moved or be larger than its window**, and a `Popover` cannot reach out of it. A menu can.
- **A dialog covers a toast**, and the time of the toast goes on meanwhile.
- **The focus is lost when a toast closes while it is on its button**, which only Tab gives it to. The next Tab goes on
  from there.
- **Assistive technology is not told which suggestion the app marks** in a `Popover` that leaves the focus in a text
  field, as the mark is only a color. It can find the suggestions and click them.
- **The content of a `SidePanel` jumps to its new size** when the panel is docked or hidden; only the panel slides.
- **A pointer that leaves the window fast may not bring out a hidden `SidePanel`**, as the last place that the compositor
  tells can be further than 10 pixels from the edge.
- **A floating `SidePanel` hides after something in it was dragged out of the window past its edge**, though it stays when
  the pointer goes there without a press.
- **In a window with the title bar of mimikit, the last 5 pixels at an edge do not bring out a `SidePanel`**, as they are
  for resizing. The 5 before them do.
- **A `Tooltip` around a `Column` or `Row` in a `Stack` takes the pointer beside its children too**, where the `Column`
  alone would let it through to what lies below.
- **The shortcuts of a window cannot change while it is open**, except that `disabled` can follow a signal.
- **A `ShortcutField` cannot record** what the compositor uses itself, nor Tab alone, Insert, media keys and those
  beyond F12. It does not tell the app when one is pressed.
- **A `ShortcutField` does not tell the app that a recording was given up**, such as by Escape, so a message from
  `accept` or `on_missing_modifier` stays until the app clears it for another reason.

## Images

- **Limits**: 16384 pixels a side, 8192 x 8192 pixels in all, 64 MiB a file. Beyond 4096 x 4096 pixels, only the first
  frame of an animation is shown.
- **An animation that decodes slower than it is shown stops** once it is a second behind. One that is only just fast
  enough keeps one of the 4 workers busy while it is seen, and four of them keep other images waiting.
- **SVG text, `<image>` and `<pattern>` are not drawn.** Convert text to paths.
- **An animated `Image` keeps two frames in memory while it is out of view**, however many there are. Of other images a
  window keeps 64 MiB.
- **A changed file is not noticed.** Make a new `ImageSource`.
- **An `Image` without a `size`, or both a `width` and a `height`, reads its file twice**, and the layout moves when it
  arrives. Keeping the file from the first time would hold all images of a list in memory that are out of view.
- **SVG filters and blend modes are not drawn**, such as shadows and blurs. The rest of the file is.
- **An SVG marker does not take the colors of its line** by `context-fill` and `context-stroke`, and an
  `opacity`, `clip-path` or `mask` on the `<marker>` itself does nothing. Set them on what is in it.
- **CSS in an SVG lacks some selectors**: of the pseudo-classes only `:root`, `:first-child` and `:last-child` work, and
  `[name*=value]` and `[name~=value]` do not. Rules with those and with `@media` do nothing. A rule sees only elements
  and attributes that mimikit reads, so `text + path` and `[data-x]` match nothing, and `[href]` also
  matches `xlink:href`.
- **The `systemLanguage` of an SVG takes the user to read English**, whatever the language of the system.
- **`vector-effect` and the CSS `transform` property are ignored** in an SVG.
- **A thin, too transparent line can show within one path of an SVG** where two of its parts that go around in opposite
  directions share an edge. Make both go the same way, or draw them as two elements.
- **A very large SVG may be refused**, as a file is not trusted to end: with more than 250,000 elements, counted again
  for each `<use>`, clip path, mask and marker, a nesting of more than 256, more than 100,000 CSS selectors, too much
  memory for its layers, or too much work. A `~` in its style sheet reaches that with some 20,000 elements beside each
  other, and more such rules with fewer.
- **A crafted SVG can keep a worker busy for some seconds and take about 1 GB** before it is refused, and 20 seconds at
  the largest size.

## Video

- **Each frame gets a new texture**, rather than the one of the frame before. What that costs is in
  [design.md](design.md#budgets).
- **A video that gets larger is less sharp until the next frame**, as frames are reduced to the size they are shown at.
- **`PushFrame` takes about 1.5 ms for a frame of 1920 x 1080** that is shown much smaller, and 5 ms for a translucent
  one. A decoder that scales down itself saves that.
- **A frame that no `Video` shows is copied all the same**, and the latest one is kept, at its full size. So a new
  `Video` has a picture at once. Stop pushing while nothing is shown to save that.
- **A large `Video` that was scrolled out of view still counts for the size of the frames**, so a small one of the same
  stream gets larger frames than it needs.
- **An error for a frame that is too large calls it an image.**
- **Only 8-bit RGBA and BGRA are taken**, so a decoder that gives YUV has to convert first.

## Graphics

- **A lost GPU device is not recovered.** The window reports an error and closes. The renderer is only chosen when the
  app starts, so it does not change to the other one either.
- **A GPU with neither OpenGL ES 3.0 nor Vulkan 1.3 is not used**: the CPU draws, if Mesa's software drivers are
  installed.
- **With OpenGL, the default, a compositor that hangs also holds up the end of the app**: the driver waits for it
  without a time limit when it presents. Vulkan gives up after a second.
- **Without a GPU, starting takes a little longer**, about 16 ms for OpenGL, as each renderer is tried again on the CPU.
  Keeping the first try is not worth the extra code.
- **The Vulkan loader must be installed**, also where only OpenGL is used, as the library links to it.
- **Without a GPU, OpenGL keeps the memory of a closed window's pictures** until something is drawn again.
- **The glyph atlas never shrinks**: up to 16 MiB of video memory for text and 64 MiB for color emoji.
- **With Vulkan, three swapchain images, where two may do.** Two would save about 16 MiB at 2560 x 1440, but might block
  the render thread in fullscreen. This needs a measurement first. With OpenGL the driver chooses the number.
- **The compositor is not told that a window is opaque**, so it may draw what lies behind it for nothing. What
  `wl_surface.set_opaque_region` would save was not measured.

## Tests

- **Presenting to a real window has no automated test.** Check it with `demo/boxes --validate`, with and
  without `--opengl`.
- **Out-of-date swapchains and a full Wayland socket are not tested**, as nothing in the tests can cause them.
