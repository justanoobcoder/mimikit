# mimikit design

Goals, decisions, and the design of what is not built yet. Milestones 0 to 12 are done: how it works is in
[architecture.md](architecture.md), what is missing in [known-issues.md](known-issues.md).

mimikit is a C++23 GUI library for native desktop apps. Linux on Wayland comes first; the design keeps other platforms
possible without building for them now. The first target is a utility app: forms, lists, settings, dialogs.

## Goals

1. Light builds: an app compiles only its own code against thin headers and a shared library.
2. Correct text input, including surrounding text, for input methods such as fcitx5.
3. The UI thread never waits for the GPU or the compositor.
4. A new platform is a new directory, not a rewrite.

Not goals for v1: X11, rich text editing, layer-shell, video, theming by CSS, a C ABI, API stability.

## Decisions

| Topic | Choice | Why |
|---|---|---|
| Language, build | C++23, Meson, no modules | Module support in tools is still uneven |
| GPU | Vulkan 1.3 | Fits a render thread; also runs on Windows and Android, and on Apple through MoltenVK |
| No usable GPU | Vulkan on lavapipe | One renderer to maintain, and CI can render without a GPU |
| UI style | Declarative, built once, updated by signals | No tree diff; state and UI cannot drift apart |
| Text | HarfBuzz, FreeType, FriBidi, libunibreak | Portable, unlike Pango. System libraries, so nothing heavy to compile |
| Fonts lookup | fontconfig, inside the Linux backend | Each platform has its own font database |
| Key layouts | libxkbcommon, inside the Wayland backend | Wayland sends key codes and an XKB keymap |
| Light or dark | The desktop portal, over sd-bus from libsystemd, inside the Linux backend | The portal is what desktops share. sd-bus is small, and runs from our `poll` loop; libdbus is harder to use right, and GDBus needs GLib |
| File dialogs | The FileChooser of the desktop portal, over the same sd-bus | The dialog is the one the user knows from other apps, also works in a sandbox, and adds no dependency |
| First frame | Waits up to 100 ms for the portal's answer | A window that starts light and turns dark flashes. A running portal answers within milliseconds; one that does not must not keep the window away |
| Layout | Own row/column/stack flex | Yoga is not in nixpkgs, and v1 needs a small subset |
| Shaders | GLSL compiled to SPIR-V by glslang at build time, embedded | No shader compiler at run time |
| Memory allocation | VulkanMemoryAllocator, in one source file | Header-only, so its compile cost is paid once |
| Tests | doctest | Small header |
| Code style | Google C++ Style with the local deviations below | Same as the user's other C++ projects |
| Errors | `std::expected`, built with `-fno-exceptions -fno-rtti` | Required by the style; start-up failures stay visible in the type |
| Themes | A built-in light and dark one, whose colors widgets pick while painting | A change of theme only repaints |
| Images | libpng, libturbojpeg, libwebp and lunasvg, inside `src/image`; GIF is decoded by hand | Small, and their simple interfaces need no `setjmp`. libwebp has a pkg-config file and composes the frames of an animation itself (libwebpdemux). librsvg brings GLib, Cairo and Pango; nanosvg knows less of SVG. giflib has no pkg-config file, and GIF is small enough to decode without one more library |
| Tooltips | A layer in the window, not a popup | There is one popup at a time, so a tooltip in one would keep a menu from opening. It cannot reach past the window |
| Rows without enough room | Children give up width down to their smallest one | Long text before a button leaves it its place, without the app having to say so |
| Dialogs | A layer in the window, not a window of its own | Needs no second surface, and is the same on every platform |
| License | MIT | Same as the other apps of the author |

## Layers

```
app code
   |
ui         widgets, layout, focus, style, accessibility roles
   |
reactive   Signal, Computed, Effect, Batch        (UI thread only)
text       shaping, line layout, editing model
scene      immutable display list
   |                              |
platform (interface)          renderer (interface)
 wayland                        vulkan
```

Rules, checked by a test that scans includes:

- Public headers (`include/mimikit/`) include only the standard library and each other. No Wayland, Vulkan or FreeType.
- Only `src/platform/<name>/` may include that platform's headers.
- `ui`, `text`, `reactive` and `scene` never know which platform or renderer is running.

The renderer interface takes a whole display list, not buffers and pipelines. A second backend then implements a handful
of drawing primitives instead of imitating Vulkan.

## API

This shape was compiled and run against a stub with GCC 16.2 and Clang 21:

```cpp
#include <cstdlib>
#include <string>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

int main() {
  auto app = ui::App::Create({.id = "dev.example.hello"});
  if (!app) {
    return EXIT_FAILURE;
  }
  const ui::Signal<std::string> name("");

  app->OpenWindow({.title = "Hello", .size = {480, 320}}, [name] {
    return ui::Column({.gap = 12, .padding = 16},
                      ui::TextField({.value = name, .placeholder = "Tên của bạn"}),
                      ui::Text([name] { return "Xin chào, " + name.get(); }),
                      ui::Button({.label = "Xoá", .on_click = [name] { name.set(""); }}));
  });
  return app->Run();
}
```

- `Signal<T>` is a cheap shared handle, so capturing it by value in a lambda cannot dangle.
- `App::Create` returns `std::expected<App, Error>`, because connecting to the compositor or Vulkan can fail.
- `Prop<T>` accepts a value, a `Signal<T>`, a `Computed<T>` or a function. Reading a signal inside the function
  subscribes to it.
- Each widget owns its effects. Destroying the widget unsubscribes them, so there is no separate scope type.
- Debug builds assert that signals are used on the thread that made them, the UI thread.
- Several `set` calls in one event handler are batched into one update.
- Changing structure is explicit: `If(condition, builder)`, `For(items, key, builder)`, and `ListView` for long lists,
  which only creates visible rows. The builder of a `For` gets a `Signal<T>` of its item, so an item that changes but
  keeps its key updates its row in place instead of building it again.
- The rows of a `ListView` may have different heights. It keeps its position as a row and a distance from it, which needs
  neither estimated heights nor a table of measured ones; the price is that the position indicator is approximate.
- `If` and `For` are transparent: a `Column` or `Row` places their content as its own children, so a hidden `If` leaves
  no gap. There is no else branch; a second `If` does that.
- Container functions are thin templates that collect children and call a non-template function.
- Known trap: a signal whose value captures its own handle is a reference cycle and leaks.

## Code style

Google C++ Style: `PascalCase` functions, `snake_case` accessors and fields, `kConstant`, `.hpp` with
`MIMIKIT_<PATH>_HPP_` guards, no exceptions, no RTTI, no `using namespace`. Two exceptions, both needed by the API:

- The constructors of `Prop<T>` and `ThemedColor` are implicit, or `.label = "Clear"` and `.color = kRed` would not
  compile.
- `Signal<T>` uses `std::shared_ptr`, because widgets and callbacks share the value and none of them outlives the
  others in a fixed order.

## Threads and frames

Implemented, so described in [architecture.md](architecture.md). The jobs of `App::Spawn` have these rules of ownership:

- A job has no owner that cancels it: `done` holds signals, which cannot dangle, and an app that wants only the newest
  result counts its requests.
- `~App` drops the jobs that wait and waits for those that run, because a thread that outlives the app could use what is
  gone.

Decided but not built yet:

- The workers also decode images and shape long text.
- Glyph rasterising may move to the workers if measurements call for it.

## Text input and surrounding text

### Portable interface

Wayland pushes a snapshot of the text, while Windows (TSF), macOS (`NSTextInputClient`) and Android
(`InputConnection`) ask for ranges on demand. The interface is therefore a document the platform can query, and the
Wayland backend builds its snapshot from it: `TextInputClient` in `src/core/text_input.hpp`.

All offsets are UTF-8 bytes, which is what Wayland uses. Backends that need UTF-16 convert at their own edge.

### Rules for the Wayland backend

1. Collect events until `done`, then apply in the order the protocol gives: remove the preedit, delete surrounding
   text, insert the commit string, compute the surrounding text to send, insert the new preedit, place its cursor.
2. One `done` is one change notification, and is never split by undo, which goes back word by word.
3. Delete lengths apply to the real document in bytes, around the cursor and excluding the selection. They are clamped
   to the document and to code point boundaries, never converted through an old snapshot.
4. After `done`, send new state only if the serial equals the number of commits sent. Otherwise apply the edit and wait
   for a matching `done`. Skip a commit that would repeat the previous state, or client and input method can loop.
5. Report every change to text, cursor or selection: typing, Backspace, paste, undo, clicks, and `Signal::set` from the
   app. Changes that did not come from the input method carry the cause `other`. Input methods may ignore the cause
   (fcitx5 does), so when such a change ends a composition, reset them: `disable` and `commit`, then `enable` with the
   whole state and `commit`.
6. Report at once, in the same event dispatch, not with the next frame.
7. Send surrounding text for an empty field too. The protocol reads a missing value as "not supported", possibly until
   the field is enabled again.
8. Send at most 4000 bytes, cut at grapheme boundaries around the cursor. A longer selection has its anchor clamped to
   the edge of the window.
9. The preedit is never part of the surrounding text. A click or focus change ends the composition. After an `enter`,
   send `disable` first if the last window was left enabled: wlroots and Umbriel do not reset the input method then.
10. Password fields send purpose `password` with the hidden and sensitive hints, and no surrounding text. Fields of
    several lines send the hint `multiline`.
11. Key events and text-input events are handled in arrival order in one queue, so a forwarded Backspace followed by a
    commit cannot swap.

### Regression tests

Each input-method problem seen in a real app becomes a test:

| Seen in | Symptom | Rule |
|---|---|---|
| Apps without delete support | `chào` becomes `chaoào` | 1, 3 |
| Firefox (GTK3) | `lã` + `s` becomes `á`: byte lengths converted through a stale copy | 3 |
| Firefox | Surrounding text is one step behind the screen | 5, 6 |
| Brave | Backspace, paste and undo are not reported | 5 |
| Slow apps | `xin chào` becomes `xin ch`: the commit overtakes the Backspace | 11 |
| Clicking elsewhere mid-word | The wrong text is deleted | 5, 9 |

The state machine has no Wayland dependency, so unit tests feed it event sequences. The tests of the Wayland backend send
such sequences over a real connection. fcitx5 with a Vietnamese input method in each of its modes is a
[manual check](development.md#input-methods) per release.

## Text rendering

Implemented, so described in [architecture.md](architecture.md).

## Room for other platforms

These cost little now and are expensive to add later:

- The platform owns the event loop. The core uses only `Post` and timers. Watching file descriptors will be in
  `mimikit/linux.hpp`.
- A drawing surface may disappear and return while the window lives, as on Android.
- Pointer events carry a kind (mouse, touch, pen) and an id.
- Windows report safe-area insets, zero on desktop.
- Popups are described by an anchor and constraints, not screen coordinates, which Wayland does not have.
- Lengths are logical pixels in `float`; only the renderer sees physical pixels.
- Every widget has a stable id and an accessibility role. AT-SPI comes later without changing widgets.

No Windows or mobile code is written until someone needs it. The fake platform and renderer in the tests keep the
interfaces honest until then.

## Milestones

| # | Content | Done when |
|---|---|---|
| 0 | Flake, Meson, formatter, linter, doctest, include-rule test | `nix build` and `nix flake check` pass |
| 1 | Wayland window, render thread, Vulkan, rounded rectangles | Resizing is smooth at scale 1.25; hiding the window does not stall; validation layers are silent |
| 2 | Font lookup, shaping, atlas, text drawing | Golden images on lavapipe match, including Vietnamese and an emoji fallback |
| 3 | Signals, layout, focus, `Text`, `Button`, `Column`, `Row`, `Scroll`, `If`, `For` | The example above runs; ASan and UBSan are clean |
| 4 | `TextField`, clipboard, undo, input method | Every regression test passes; the input method works in all its modes |
| 5 | `ListView`, `Checkbox`, `Switch`, `Select` with popup, dialog, light and dark theme | A sample settings app uses all of them |
| 6 | `App::Spawn`, context menus, also in `TextField`, type-ahead in `Select` and `ListView`, popups that follow their anchor | A sample file browser uses all of them; the input method types correctly also when a menu opens in the middle of a word |
| 7 | Rows that shrink, text cut with an ellipsis, `Slider`, `ProgressBar`, `MenuButton`, `Tooltip`, scrollbars to drag, `Image`, `Icon`, icons in buttons and menus | A sample image browser uses all of them; an idle window still uses no CPU |
| 8 | Theme colors for apps, an accent color, `Box`, `Separator`, a primary button, a sidebar style for `ListView`, `ShortcutField`, a smallest window size | `demo/preferences`, a settings window with a sidebar, cards and editable tables, uses all of them at scale 1 and 1.25; an idle window still uses no CPU |
| 9 | A hand over what can be clicked, flat and selected buttons, `Clickable`, headings in a `ListView`, shortcuts of a window, `FocusHandle`, an icon and a hint in a `TextField`, font families, a background color, round images, gradients | `demo/inbox`, a mail window in three columns, uses all of them at scale 1 and 1.25; an idle window still uses no CPU |
| 10 | File dialogs, `Segmented`, round corners one by one, dialogs without padding | `demo/mail_settings`, the settings dialog of a mail app, uses all of them; exporting and importing go through the dialog of the desktop |
| 11 | `Reorderable`, gradients to the right, shadows | The accounts in `demo/mail_settings` are sorted by dragging, at scale 1 and 1.25; an idle window still uses no CPU |
| 12 | `TextArea`, fields without a frame, shortcuts of a dialog | The dialog of `demo/inbox` that writes a message uses all of them, at scale 1 and 1.25; the input method types correctly across lines; an idle window still uses no CPU |
| 13 | The primary selection, drags that select words and paragraphs, touchpads that let the view go on, scrolling to the side | Text goes to and from another app with the middle button; a fling comes to rest and then the window uses no CPU |

### Budgets

Targets, not measurements. Checked from milestone 1 on the development machine:

- Clean debug build of the library: under 30 s.
- Rebuild after changing one small app file, with linking: under 2 s, checked with `demo/form` and `demo/hello`. The
  first `ListView` in a file adds under 0.6 s and each further one under 0.3 s, checked by compiling the demos with and
  without what `ListView` instantiates. Longer files take longer, mostly for the code of the app, so the larger demos
  are measured but have no limit. Until the lists were made lighter, the limit was 2 s for any file, which is what "over
  the budget" means in the older measurements below.
- An idle window uses no CPU and submits no frames.

Measured at milestone 1 (RTX 4050, driver 620.85, debug build): clean build 5.4 s, rebuild 1.7 s with linking, idle
window 0 CPU ticks in 1.5 s. While resizing at scale 1.25 and 144 Hz, frames were 6.9 ms apart (median, 10.6 ms at
worst), and every configure was answered about one frame later.

Measured at milestone 2, with a debug build in a headless compositor and the installed fonts: loading the fontconfig
configuration took 7 to 11 ms and preparing and wrapping the text of `demo/text` for the first time 5 to 8 ms. Its first
frame came about 15 ms after that of `demo/boxes` and its peak memory was 8 MiB higher (52 MiB with cold caches). A
window without text costs the same as before.

Measured at milestone 3, with a debug build: clean build of the library 6.5 s; rebuilding `demo/hello`, an app that uses
only the public headers, 1.8 s with linking, which leaves little room; `mimikit.hpp` alone takes 0.46 s of that. An idle
window used no CPU in 1.5 s. Peak memory in a headless compositor was 121 MiB, against 123 MiB for `demo/text` and
115 MiB for `demo/boxes`. A `Scroll` with 1000 rows of text (release build) took 5 to 7 ms for its first frame and about
0.01 ms for each frame while scrolling.

Measured at milestone 4, with a debug build: clean build of the library 7.9 s; rebuilding `demo/form` 1.4 s with linking. A
window with a focused text field used no CPU and sent no request in 4 s. Its peak memory was that of `demo/hello`. The input method
typed correctly in all four of its modes (Preedit, Forward, Virtkey, Surrounding), at scale 1 and 1.25.

Measured at milestone 5, with a debug build: clean build of the library 9.4 s; rebuilding `demo/form` 1.5 s with
linking. `demo/settings` takes 2.6 s, over the budget: each of its two `ListView`s costs about 0.5 s of templates, which
other containers for the rows did not lower at the time. A `ListView` of 100,000 rows (release build) took 4 to 6 ms for
its first frame and under 0.02 ms for each frame while scrolling. Asking the desktop for its color scheme took 5 ms,
which the first window waits for, and libsystemd and the theme 1.7 MiB of memory. An open popup cost under 1 MiB, and 20
more left nothing behind. An idle window with every widget used no CPU and sent no request in 3 s. The input method typed correctly
in all four modes also when a popup or a dialog opened in the middle of a word.

Measured at milestone 6, with a debug build: clean build of the library 10.3 s; rebuilding `demo/form` 1.5 s with
linking, and `demo/hello`, which includes every public header, 1.9 s. `demo/files` takes 2.8 s, over the budget like
`demo/settings` and for the same reason. A key typed in a list of 10,000 items that matches none took 0.8 ms (release
build). An idle window with workers that wait used no CPU and sent no request in 2 s. The input method typed correctly in all four
modes, at scale 1 and 1.25, also when a menu opened in the middle of a word and when text was pasted from it.

Measured at milestone 7, with a debug build: clean build of the library 14.8 s, against 10.3 s before; rebuilding
`demo/form` 1.6 s with linking. `demo/gallery` takes 3.8 s, over the budget for the same reason as `demo/files`. A
window without images takes 11 MiB of video memory as before, and 1.3 MiB more memory for the new libraries. 100 images
of 640 by 400 pixels, shown at 96 by 60, added 17 MiB of video memory and 15 MiB of memory, and 100 photos of 24
megapixels the same video memory and 23 MiB. Once its pictures are decoded, `demo/gallery` used no CPU and sent no
request in 1.5 s. The input method typed correctly in all four modes, at scale 1 and 1.25.

Measured at milestone 8, with a debug build: clean build of the library 15.6 s; rebuilding `demo/form` 1.6 s with
linking, and `demo/hello`, which includes every public header, 2.1 s, now just over the budget. `demo/preferences`, with
three `ListView`s, takes 4.2 s. Idle at scale 1.25, it used no CPU and sent no request in 2 s, with a peak memory of
125 MiB.

Measured at milestone 9, with a debug build: clean build of the library 16.3 s; rebuilding `demo/form` 1.6 s with
linking, and `demo/hello` 2.0 s. `demo/inbox` takes 3.9 s, over the budget for the same reason as `demo/files`. Idle at
scale 1.25, it used no CPU and sent no request in 3 s, with a peak memory of 126 MiB. The input method typed correctly in all four
modes in its search field, at scale 1 and 1.25.

Measured with animated images: clean debug build of the library 18.7 s, against 17.6 s just before them. In a release
build in a headless compositor, a window with one `Image` of a GIF of 480 by 270 pixels, 50 frames at 20 per second,
used 0.41 to 0.52 s of CPU in 10 s and sent 20 frames a second; with a GIF of its first frame alone it used none. Peak
memory was 123 MiB for both, and video memory 13 MiB for both, in the whole MiB that the driver reports. Once an
animation that plays once had ended, the window used no CPU and sent no request in 10 s. Decoding a frame of it took
0.36 ms of CPU. A new texture and staging buffer for each frame cost 0.07 ms of CPU and 0.13 ms of time, measured by
drawing offscreen, which is about 3% of what the animation used: keeping them for the next frame is not worth it.

Measured at milestone 12, with a debug build: clean build of the library 19.7 s, against 19.0 s just before it;
rebuilding `demo/form` 1.6 s with linking, and `demo/hello` 2.1 s, both as before. `demo/inbox` takes 4.4 s, against
4.1 s without its dialog, over the budget for the same reason as `demo/files`. An inserted letter in a `TextArea` costs
under 0.1 ms of layout in 10 KB and 0.2 to 0.45 ms in 1 MiB (release build), where laying out all of it takes 172 ms.
With its dialog open and text in it, `demo/inbox` used no CPU and sent no request in 3 s, at scale 1 and 1.25, and
opening the dialog added 0.4 MiB to its peak memory. The input method typed correctly in all four modes, at scale 1 and 1.25, over
several and wrapped lines, across a joined line, after a click in the middle of a word, and with undo and redo.

Measured at milestone 13 with a debug build in a headless compositor at 60 Hz: an app with a `TextArea` and a `Scroll`
of 300 long lines presented no frame and used no CPU in 1 s once a fling had come to rest. Taking the last half pixel of
a fling in one step saves 7 of 96 frames, of 10 ms each, for fingers at 900 pixels per second.

Measured after `Prop` and the lists were made lighter to compile, with a debug build and with linking: rebuilding
`demo/inbox` takes 3.5 s, against 4.4 s before, `demo/preferences` 3.1 s (4.1 s), `demo/files` 2.6 s (3.4 s),
`demo/settings` 2.5 s (3.2 s), `demo/hello` 1.8 s (2.1 s) and `demo/form` 1.5 s (1.7 s). A clean build of the library
stays at 20 s. The lists were only part of the cost: the three of `demo/inbox` took 0.9 of its 4.4 s, and take 0.6 s
now, the two of `demo/settings` 0.7 s and the one of `demo/files` 0.5 s. As much came from the `std::variant` in each
`Prop<T>`. What is left above the 0.6 s of the headers is mostly the code of the app itself, such as a `std::function`
for each lambda, so an app with many lines is quicker to rebuild when it is split into several files. Two more changes
to `Signal` gained 2 to 5% and were dropped: instantiating the usual ones in the library, and doing without
`std::make_shared`. Matching 100,000 items after a change (release build) takes 15 ms with strings as keys, against 26
ms before, and 4 ms with integers, as before; the first time with integers takes 2.6 ms, against 1.5 ms.

## Risks

- **Vulkan start-up time and memory** may be high for a small utility. If they become unacceptable, an OpenGL ES backend
  fits behind the same renderer interface. Milestone 1 measured, with the driver included: 130 to 160 ms from start to
  the first frame shown (240 to 580 ms with cold caches), 111 MiB of peak memory and 17 MiB of video memory. About 35 ms
  and 41 MiB of that is the Vulkan loader opening every installed driver. An app must not choose a driver for its user,
  but `VK_LOADER_DRIVERS_SELECT='*nvidia*'` in the session avoids it, and hides all other GPUs and lavapipe.
- **Compositors without server-side decorations** (GNOME) need a title bar drawn by mimikit. Umbriel does not, so v1
  only requests server-side decorations and records the gap.
- **Swapchain resizing** can show a stale frame or stutter while dragging. Milestone 1 tests this first.
