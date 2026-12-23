# Known issues

What is missing or imperfect on purpose, with the reason. Remove an entry when it is fixed.

## App

- **A window closed last stays on screen until the `App` is destroyed or `Run` runs again**, because the task that
  destroys it may still be waiting when `Run` returns. A program that goes on working after `Run` would have to destroy
  its `App` first.
- **Destroying the `App` waits for the running jobs while its windows stay on screen**, frozen, for the same reason. A
  thread cannot be stopped from outside, so a long job needs a flag of the app that ends it.

## File dialogs

- **One file at a time**: no choice of several, of a directory, or of file types, and the app cannot say in which
  directory the dialog starts. The portal has all of these; no app has needed them yet.
- **An open dialog cannot be closed by the app**, except by destroying the `App`.
- **The windows can be used while a dialog is open**, unless the desktop prevents it, so an app that allows only one
  dialog must see to it itself.

## Wayland

- **No title bar without server-side decorations** (GNOME). mimikit only asks for server-side decorations; Umbriel
  draws them.
- **Scale is 1 without fractional-scale-v1 and viewporter.** Integer `wl_output` scales are not read. The compositor
  then scales the window up, which is blurry.
- **Unmaximizing keeps the maximized size** if the compositor leaves the size to the window. Most compositors, Umbriel
  included, send the size to restore.
- **No touch or pen.** Only the pointer and the keyboard of the seat are used; tablet-v2 and `wl_touch` are not.
- **Dead keys and Compose sequences do nothing without an input method.** libxkbcommon composes them from the
  installed Compose files, which mimikit does not read.
- **The cursor is not set without cursor-shape-v1.** It then stays whatever it was when the pointer came in. Setting
  it by hand would need a cursor theme and libwayland-cursor.
- **Actions, languages and preedit styles of text-input-v3 version 2 are ignored.** A preedit is always underlined, with
  its cursor or highlight.
- **With version 2 of text-input-v3, the popup may start at an old place** if the input method starts while a text field
  is already focused and the window idle: the cursor rectangle only applies with the next frame, which the first
  composed letter causes.
- **An edit that the input method made from an outdated state is reported late**, with its next `done` or the next change
  by the user, as the protocol asks. Until then the input method does not know the result.
- **Only the first seat is used**, and no other takes its place if the compositor removes it.
- **The clipboard is lost when the app exits**, unless a clipboard manager keeps it: on Wayland the owner serves every
  paste itself.
- **The clipboard holds text only**, and a paste longer than 1 MiB is cut there.
- **A popup cannot follow its anchor on a compositor with only version 1 or 2 of `xdg_wm_base`**, which have no
  `xdg_popup.reposition`: it is closed when the widget that opened it moves.
- **No drag and drop.**
- **The middle button moves the caret also when there is nothing to paste**, or the compositor has turned that off, as
  the answer only comes later, or never.
- **Only text in fields and areas can be selected**, so that of a `Text` can neither be copied nor become the primary
  selection.
- **A copy the compositor refuses goes unnoticed**, such as one made without recent input: the app then keeps pasting
  its own text, also when another client takes the selection, until it copies again. The protocol sends no answer to
  `set_selection`. The primary selection does not have this problem, as it goes through the compositor also then.
- **A lost session bus is not reconnected.** The color scheme then stays as it was.
- **A wheel is slow before `wl_seat` version 5**, because only the raw axis value is known, not the notches. It does not
  glide then either.

## Text

- **COLRv1 and SVG color glyphs are not drawn** in color: FreeType only hands out their layers and documents, and
  drawing them needs a 2D vector renderer. Such a font shows its plain outlines, or nothing if it has none.
  COLRv0 is left to FreeType and untested, because no fixed font has it.
- **Glyphs with a side over 1024 pixels are not drawn**, so that a huge font size cannot take unbounded memory.
  Drawing them as paths would need a second renderer.
- **PCF, BDF, Type 1 and WOFF fonts are not used**, because HarfBuzz cannot read them. A family installed only in such
  a format is replaced by another.
- **A frame that needs more glyphs than a 4096x4096 image holds** leaves the rest out, and rasterizes all of them again
  in every frame. Text that fits a 4K screen is far below that, unless it overlaps itself. Drawing in several passes
  would fix it.
- **The atlas never shrinks**, and an image grows to 4096x4096 (16 MiB of video memory for coverage, 64 MiB for color)
  before anything is thrown out, even if most of it is no longer drawn. Evicting by age would need free space inside
  an image, which the shelf packer does not track.
- **A staging buffer keeps the size of the largest upload** of its frame slot. Textures of pictures do not use it.
- **Bitmap glyphs larger than their largest strike** are scaled up without smoothing, so very large emoji look blocky.
- **A font file truncated or rewritten in place while mapped crashes the process** with `SIGBUS`, or shows garbage.
  Package managers replace files instead, which is safe. Copying every font into memory would cost tens of megabytes for
  CJK and emoji fonts.
- **Fonts installed or removed while the app runs are not noticed.** Lookups are cached for the life of the provider.
- **Every font used stays open and mapped** until the app ends, in the font provider, the shaper and the renderer. The
  kernel can drop the pages of a mapped file, so this costs little.
- **No synthetic bold or italic.** A family without the style asked for is shown in the style it has.
- **No tab stops.** A tab is as wide as a space. Other control characters are invisible.
- **No language is passed to HarfBuzz**, so the `locl` rules of a font, such as Serbian or Turkish forms, never apply.
  It needs a decision on how an app names the language of its text.
- **A break at a soft hyphen draws no hyphen.**
- **The optical size axis (`opsz`) does not follow the text size.** It is what fontconfig set for the font.
- **Each item is shaped without the text around it**, so letters are not joined or kerned across a change of font, such
  as a fallback in the middle of an Arabic word.
- **A caret between two directions is shown at one place only**, at the letter after it, though it also belongs to
  where the letter before it ends.
- **Characters that take no room, such as a zero width space, share their caret position** with their neighbour, so a
  click cannot reach every offset around them.
- **Right-to-left lines are only aligned to the right when a maximum width is given.** Without one they start at the
  left like the others.
- **A search ignores case only in Latin, Greek and basic Cyrillic letters.** Capitals of Armenian, Georgian, the extended
  Cyrillic letters and some Latin ones, such as "Ə", are only found as written, because HarfBuzz has no case mapping and
  that of the C library follows the locale.
- **A search ignores the diacritics of Latin letters only**, and of them only those that are marks of their own: "o"
  does not find "ø" or "ł". Greek accents count. A letter also finds those that decompose to it and a mark, such as
  Cyrillic "и" finding "й".
- **A change to a text prepares all of it again**, on the UI thread: nothing is cached between texts. A label takes
  about 2 microseconds, and 700 bytes about 80 (release build). Only a `TextArea` lays out just the paragraphs that
  changed.

## Drawing

- **Strokes that share an end overlap there**, so a translucent tick is darker at its joint. Joined lines would need a
  path of their own.
- **A `Box` does not cut off its child at the round corners.** Clips are rectangles; round ones would need every shader
  to know the corners. Its padding keeps the child away from them, or the child is a `Box` with the same `corners`. Only
  an `Image` rounds its own corners, with `ImageOptions::radius`.
- **A `Separator` is only horizontal.** A `Box` with a width of 1 and a fill stands in for a vertical one, but at a
  fractional scale it is one or two physical pixels wide, depending on where it is.
- **A background of the app near white leaves buttons distinct, but not fields, cards and dialogs**: these are paler
  than the background, and nothing is paler than white. Their borders remain. A slightly darker one avoids it.
- **A gradient of a `Box` only goes down or to the right**, between two colors.
- **The accent of an app is used as it is**, also if it hardly stands out from the background, as a pale one does in the
  light theme. A black or white one does not change when the pointer is on it.

## Images

- **No icon themes.** An app brings its own icons; those of the desktop cannot be asked for by name.
- **Only PNG, JPEG, GIF, WebP and SVG.** No AVIF or other formats.
- **A cut-off animated WebP is refused as a whole**, as libwebpdemux wants all of the file. A cut-off GIF is shown, and
  plays its whole frames once.
- **An animation cannot be paused**, and the desktop's setting for fewer animations is not read.
- **Each `Image` plays its animation for itself**: a source that is shown twice is decoded twice, and the two may not be
  in step. A row of a `ListView` that comes back starts again.
- **Each frame of an animation repaints its whole window**, and uploads the frame as a new texture.
- **A frame of an ended animation is stretched** when the `Image` is resized, as nothing is decoded any more.
- **No APNG.** An animated PNG shows its still image; its frames would need a patched libpng and `setjmp`.
- **A GIF or WebP with a canvas of more than 4096 x 4096 pixels is not animated**, only its first frame is decoded.
- **Some broken GIFs that other viewers show are refused**: an image whose data has fewer pixels than are needed of it,
  and a logical screen of size 0. An image beyond the screen may have at most 8192 x 8192 pixels, and in an animation at
  most 4096 x 4096 of them in the rows that are decompressed for each frame: those down to the bottom of the screen, or
  all of an interlaced one.
- **Color profiles are ignored**, so an image in a wide gamut looks pale. libpng does apply the gamma and primaries of
  a PNG without a profile.
- **The limits** are 16384 pixels a side, 8192 x 8192 pixels in all and 64 MiB a file. Images beyond them are refused,
  also if they would be shown much smaller.
- **A JPEG with any warning of libjpeg is refused**, such as one with stray bytes that other viewers skip, because a
  truncated file only gets a warning. A CMYK JPEG is refused as well.
- **The EXIF orientation of a PNG or WebP is ignored**; that of a JPEG is followed.
- **An image is reduced only by halving**, so it can be up to twice as wide as shown, and is then scaled when drawn.
- **A color image is freed with the last widget that shows it or waits for it**, so one that was scrolled out of a
  `ListView` and comes back is decoded again, and is blank until then. In a `Scroll` the widgets stay, and with them the
  images that have been in view.
- **A changed file is not noticed.** It is read again for a size that was not decoded yet, or by a new `ImageSource`,
  which is also what a failed one needs.
- **A mask stays with its source** for each size it was asked for, such as after a change of the scale. It is small.
- **A PNG as an `Icon` is rarely exactly in its size**, as it is only halved, so it is scaled when drawn.
- **An `Image` without a size reads its file twice**: for its size, and then to decode it. In a `Scroll`, such images
  take no height until then, so the files of all of them are read, though only those in view are decoded.
- **SVG text, `<image>` and `<pattern>` are not drawn**, see [why](architecture.md#images). An icon needs its text as
  paths. `.svgz` is not read.
- **A crafted SVG can still keep a worker busy, or use much memory**: references that a `<style>` sheet adds are not
  counted by the limits, and neither is the work of long dashed strokes or huge shapes. There are at most 4 workers, and
  `~App` waits for those that run, so such files can hold up other jobs and the end of the app.
- **A bitmap wider or higher than the GPU's largest image is not drawn**: that is at least 4096 pixels, and 16384 on
  most desktop GPUs, and bitmaps go to 16384. Halving it for the upload would show it.
- **The texture of a picture that is gone stays until a window draws again**, and so does the staging buffer of an
  upload, which is as large as the picture: an app that goes idle right after keeps both.
- **A mask stays in the glyph atlas after its bitmap is gone**, until the coverage image is replaced, as glyphs do. Each
  change of scale adds the icons at their new size.
- **Every picture that is not a mask in the atlas is its own draw call**, unless neighbours show the same bitmap.

## Text fields

- **The caret moves in the order of the text**, so in right-to-left text Left moves it to the right.
- **Enter during a composition costs one undo that does nothing**, if the app also rewrites the text, for example to
  capitals: the rewrite becomes a step of its own, as it cannot be told from what `on_submit` sets.
- **The whole text is laid out again on each edit**, on the UI thread. A keystroke and its frame take about 40
  microseconds with 100 bytes and 2 milliseconds with 10000 (release build). A paste may bring up to 1 MiB, after which
  every keystroke takes about 0.2 s. Nobody edits that much in one line, and a lower limit would cut texts silently.

## Text areas

- **A paragraph is laid out again as a whole on each edit**, so a very long text without line breaks costs what it
  would in a `TextField`. Elsewhere, laying out after an inserted letter takes under 0.1 ms in 10 KB, and in 1 MiB 0.2 to
  0.45 ms, the more the shorter the paragraphs are (release build). A new width wraps every paragraph, which takes 45 ms
  for 1 MiB.
- **A long text takes much memory**: its layout is about 80 times as large as the text, so 82 MiB for 1 MiB, as each
  paragraph keeps what it needs to wrap again.
- **Moving the caret copies the whole text**, as an edit does a few times: 0.15 ms with 1 MiB. A counter of the changes
  would avoid it, but has to be kept right.
- **The code that scrolls an area repeats that of a `Scroll`**, about 25 lines. An area first has to lay out its text, so
  sharing them would save little.
- **Indenting many lines takes much memory for undo**: each step keeps all of the lines before and after, so about 2 MiB
  for each Tab with 1 MiB selected, and up to 200 steps are kept. Keeping only what changed in each line would make the
  history more complex, and short texts do not notice it.
- **There are no tab characters.** With `tab_indents` Tab types spaces, and pasted tabs become one space each, as layout
  has no tab stops. Spaces line up at the start of lines, but not after letters of different widths.
- **The caret moves in the order of the text**, as in a `TextField`, also with Home and End on right-to-left lines.
- **Without a frame, the strip that takes the pointer for the scrollbar is wider than the room left for it**, so a
  click on the last 4 pixels of the text goes to the scrollbar while the text does not fit.
- **No signal or callback for Ctrl+Enter.** It goes to the widgets around the area and the shortcuts of the window or
  dialog.

## Checkboxes and switches

- **No mixed state** for a checkbox that stands for several.
- **The reduced-motion setting of the desktop is not read**: the knob of a switch and the rows of a `Reorderable`
  always slide, and a `ProgressBar` of unknown progress always moves.

## Select

- **The popup is as wide as the `Select`.** A longer item wraps in it, and is cut off in the `Select` itself.
- **Without a grab, a click into another app leaves the popup open.** It has one after a click or a key, except on a
  compositor that refuses it.

## Segmented controls

- **A segment that is scrolled under a resting pointer is only marked once the pointer moves**, as a widget is not told
  where the pointer is when only its hover changes. Until then none is marked, or the one the pointer was last on. A
  click chooses the right one all the same.
- **The items cannot change** while the widget exists, as no app has needed it. An `If` or a `For` around it makes a new
  one.

## Shortcut fields

- **A shortcut that the compositor uses cannot be recorded**, as its keys never arrive. keyboard-shortcuts-inhibit would
  ask for them, but the user could then not leave the field with those keys either.
- **Only characters and F1 to F12 can be recorded**, not Enter, Tab, Escape, Backspace, Insert, Delete, the arrows,
  Home, End, Page Up, Page Down or higher function keys. A shortcut can name "Enter", which a `ShortcutField` shows, but
  the field does not record it; the others have no names.
- **Ctrl+Alt+F1 to F12 cannot be recorded** in the usual layouts, which give these keys the meaning of switching the
  virtual terminal.
- **A shortcut recorded in a Cyrillic layout has the Cyrillic letter**, not the Latin one of another layout.
- **The shortcuts of a window cannot change while it is open**, so a recorded one only takes effect in the next window.
- **The code that sizes and centers the text repeats that of a `Select`**, about 10 lines. The two differ in the room for
  the arrow, so sharing them would save little.

## Context menus

- **No submenus, shortcuts shown beside the labels, or menu bars.**
- **A press of the secondary button in another window of the app, while a popup is open, only closes the popup**: the
  new menu is refused until the old popup is gone.
- **A menu around a `ListView` stays where it is when the list is scrolled**, as the list itself does not move. The menu
  of a row follows the row.
- **The keys open the menu of a row of a `ListView` only if the row as a whole has it**, not one of several widgets in
  the row.

## Tooltips

- **The keyboard focus shows no tooltip**, only the pointer does.
- **A tooltip does not reach past its window**, so in a small one it may cover its widget. Popups have their own.

## Vulkan

- **The GPU is chosen before the window exists**, so `CreateTarget` can fail on a machine where the first choice cannot
  present to the compositor, even if another GPU could.
- **A lost device is not recovered.** The window reports an error.
- **Out-of-date and suboptimal swapchains are handled but not tested**, because nothing in the tests can cause them.
- **Three swapchain images, where two may do.** Two would save about 16 MiB of video memory at 2560x1440. On a real
  output with direct scanout the compositor may hold a buffer until the next refresh, which would block the render
  thread, so this needs a measurement in fullscreen first.
- **Format and present mode are queried again on every resize.** Caching them saved 0.4 ms per resize on lavapipe and
  nothing on NVIDIA, which is not worth the state.

## Layout

- **Rows that shrink inside each other are measured again and again**: each level doubles the work, from about 60
  measurements with 4 levels to 15,000 with 12. Usual windows nest 2 or 3.
- **A long word makes a row too wide.** A `Text` shrinks in a `Row` only to its longest word, also with `Grow`, so a
  path or a link without spaces pushes what follows it past the end. It still breaks where nothing has to shrink, such
  as when it is alone in its row. With `max_lines` it is cut with an ellipsis instead.
- **A `Scroll` in a `Column` must be wrapped in `Grow`**, or it is as high as its content and reaches past the column,
  because nothing shrinks in a column.
- **Every child is still looked at when painting**, to see whether it is in view. This is one comparison each; use a
  `ListView` for very many rows.

## Reordering

- **A drag that starts close to the edge of a `Scroll` scrolls it at once**, slowly, until the pointer has left the 32
  pixels there, also if it moves away from the edge.
- **A dragged row is not drawn while its list is scrolled wholly out of view**, as the list is then not painted. It is
  back once some of the list is seen.
- **All rows are built and laid out**, as in a `For`: there is no reordering in a `ListView`.
- **A drag that starts in the moment between a change of the rows and the next frame does nothing**, as it is not known
  yet where the rows are. The user has to press again.
- **A row cannot be dragged to another list, or out of the window.**
- **A row that slides is hit where it will stand**, for the 0.16 seconds that this takes.

## Dialogs

- **A dialog cannot be moved or resized, and is not a window of its own**: it is a layer in its window, so it is never
  larger than it.
- **A dialog in a `ListView` row closes when the row is destroyed**, which without the focus in the dialog can happen
  when the window gets smaller. Put a dialog that must stay outside of the list.

## Scrolling

- **After a drag that selects words up to where a line of a `TextArea` wraps, the caret is drawn at the start of the
  next line.** The selection is right.
- **Fingers put back on the touchpad do not stop a view that goes on by itself** until they move or press, because
  wl_pointer says nothing about fingers that rest. The hold gesture of pointer-gestures-unstable-v1 would tell.
- **Only the wheel and a touchpad glide.** The keys and a press on the track jump, and the wheel cannot be told to jump,
  as the desktop's setting for fewer animations is not read.
- **A glide ends early when the next notch goes to another view**, as when a page scrolls a list under the pointer: the
  page keeps what it has moved so far. Moving the rest at once would show as a jump.
- **The first frame of a glide hardly moves**, because it is painted right after the event that starts the clock. It is
  a delay of one frame, not tried on a real wheel yet.
- **Only a `Scroll` moves to the side**, and only with `horizontal`. A `ListView` and a `TextArea` have no such option
  and ignore movements to the side.
- **Shift turns the wheel to the side only while the window has the keyboard**, because a compositor says which
  modifiers are held only to that window. Over a view that cannot go there, such a wheel does nothing.
- **Home, End and the Page keys never go to the side.**
- **A press on the track of a scrollbar scrolls one page**, and holding it does not go on.
- **The strip of a scrollbar, 12 pixels, takes the pointer from the content under it.** Of nested ones whose strips are
  in the same place, only that of the outer one can be used.
- **The keys only scroll while the focus is in the `Scroll`**: without a focus, no key goes anywhere.
- **The indicator of a `ListView` is approximate** if its rows have different heights, and may change its length while
  scrolling, because the heights of rows that were never shown are unknown. So it may move a little when a drag of it
  ends, and near the end of a drag the list may skip some rows, if their heights differ much.
- **A `ListView` selects one row at most.**
- **No input method composes in a `ListView` or a `Select`**: typing goes by what the keys type, as only a text field
  talks to the input method. The plain letters of a Vietnamese word find it.
- **After the selected item is removed from the list, no row is selected**, and Down starts at the first one, unless the
  app selects another.

## Signals

- **Reading a signal or a computed copies the value**, so that no reference can dangle. A large list costs a copy at
  every read; a `shared_ptr` to it in the signal avoids that.
- **A type that declares `==` without being able to compare does not compile** in a signal. Containers are checked one
  level down through their `value_type`, but not a `std::map` or `std::pair` of values without `==`.
- **A `Computed` that reads itself is only caught by an assert**, so in a release build it is undefined behavior. The
  header forbids it; a check would run at every read.
- **The run limit can stop an effect that does not trigger itself**, if it runs more than 100 times in one update and
  almost all of these runs come from effects made and destroyed in that same update. They cannot be told from a loop
  that replaces its effect on each turn.

## Props

- **A `Prop` is larger than its value needs**, such as 72 bytes for one of a `std::string`, as it has room for a constant
  and for a function. A `std::variant` takes 40, but much longer to compile in each app; a union by hand would save both.
- **A `Prop` of a type that cannot be copied says that it can be**, and fails to compile when it is. Such types never
  worked, as reading a `Prop` returns a copy.

## Tests

- The window target has no automated test. `demo/boxes --validate` checks it by hand: resize it, hide it, and change the
  scale. It could run against a headless compositor on lavapipe.
- Nothing tests a full Wayland socket (`EAGAIN` when flushing), because the test would have to stop the compositor from
  reading for long enough.
- LeakSanitizer and ThreadSanitizer do not see inside lavapipe; `tests/meson.build` and `tests/tsan.supp` explain what
  is left out.
