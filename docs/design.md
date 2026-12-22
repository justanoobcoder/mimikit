# mimikit design

Status: milestones 0 and 1 are done; see "Milestones". What is known to be missing is in `known-issues.md`.

mimikit is a C++23 GUI library for native desktop apps. Linux on Wayland comes first; the design keeps other platforms
possible without building for them now. The first target is a utility app: forms, lists, settings, dialogs.

## Goals

1. Light builds: an app compiles only its own code against thin headers and a shared library.
2. Correct text input, including surrounding text, for input methods such as fcitx5.
3. The UI thread never waits for the GPU or the compositor.
4. A new platform is a new directory, not a rewrite.

Not goals for v1: X11, multi-line or rich text editing, layer-shell, video, theming by CSS, a C ABI, API stability.

## Decisions

| Topic | Choice | Why |
|---|---|---|
| Language, build | C++23, Meson, no modules | Module support in tools is still uneven |
| GPU | Vulkan 1.3 | Fits a render thread; also runs on Windows and Android, and on Apple through MoltenVK |
| No usable GPU | Vulkan on lavapipe | One renderer to maintain, and CI can render without a GPU |
| UI style | Declarative, built once, updated by signals | No tree diff; state and UI cannot drift apart |
| Text | HarfBuzz, FreeType, FriBidi, libunibreak | Portable, unlike Pango. System libraries, so nothing heavy to compile |
| Fonts lookup | fontconfig, inside the Linux backend | Each platform has its own font database |
| Layout | Own row/column/stack flex | Yoga is not in nixpkgs, and v1 needs a small subset |
| Shaders | GLSL compiled to SPIR-V by glslang at build time, embedded | No shader compiler at run time |
| Memory allocation | VulkanMemoryAllocator, in one source file | Header-only, so its compile cost is paid once |
| Tests | doctest | Small header |
| Code style | Google C++ Style with the local deviations below | Same as the user's other C++ projects |
| Errors | `std::expected`, built with `-fno-exceptions -fno-rtti` | Required by the style; start-up failures stay visible in the type |
| License | MIT | Same as the other apps of the author |

## Layers

```
app code
   |
ui         widgets, layout, focus, style, accessibility roles
   |
reactive   Signal, Computed, effects, scopes      (UI thread only)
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
- `Prop<T>` accepts a value, a `Signal<T>` or a function. Reading a signal inside the function subscribes to it.
- Each widget owns its effects. Destroying the widget unsubscribes them.
- Several `set` calls in one event handler are batched into one update.
- Changing structure is explicit: `If(condition, builder)`, `For(items, key, builder)`, and `ListView` for long lists,
  which only creates visible rows.
- Container functions are thin templates that collect children and call a non-template function.
- Known trap: a signal whose value captures its own handle is a reference cycle and leaks.

## Code style

Google C++ Style: `PascalCase` functions, `snake_case` accessors and fields, `kConstant`, `.hpp` with
`MIMIKIT_<PATH>_HPP_` guards, no exceptions, no RTTI, no `using namespace`. Two exceptions, both needed by the API:

- The constructors of `Prop<T>` are implicit, or `.label = "Clear"` would not compile.
- `Signal<T>` uses `std::shared_ptr`, because widgets and callbacks share the value and none of them outlives the
  others in a fixed order.

## Threads

| Thread | Owns |
|---|---|
| UI (the main thread) | Platform event loop, widgets, signals, layout, text editing, input methods |
| Render (one per process) | Vulkan device, swapchains, glyph atlas, every `wl_surface.commit` |
| Workers (a small pool) | Image decoding, shaping of long text, the app's own background jobs |

- Widgets and signals are not locked. Another thread hands work back with `App::Post(fn)`. Debug builds assert that
  signals are touched on the UI thread.
- `App::Spawn(work, done)` runs `work` on a worker and `done` on the UI thread. It is dropped if its owner is destroyed.
- The UI thread stays the main thread because macOS requires it, and Windows ties windows to the thread that made them.
- One render thread is enough: a GUI frame is a few draw calls, so recording commands in parallel would add
  synchronisation and gain nothing. Glyph rasterising may move to the workers if measurements call for it.

### A frame

1. An event or signal marks widgets dirty. Nothing is drawn while nothing changes.
2. The UI thread runs effects, lays out, and builds an immutable `Frame`: the display list and the buffer size. The
   surface state goes along as a closure that the render thread runs right before it presents.
3. The render thread draws and presents.
4. The compositor's frame callback allows the next frame. Until then changes only mark the window dirty, so at most one
   frame per window is in flight, and any number of changes become one frame.

Closing a window does not wait either. The render thread first finishes the window's queued frames and destroys its
target, then hands the platform's window back to the UI thread, which destroys it. The platform must therefore outlive
the render thread, and the render thread the windows.

Every frame redraws the whole window. Damage tracking is left out until a measurement shows that it pays off.

The surface state travels with the frame because Wayland applies it on `wl_surface.commit`, which happens inside
`vkQueuePresentKHR`:

- `xdg_surface.ack_configure`, the viewport size and the request for the next frame callback are sent by the render thread right before the
  present of the frame laid out for them.
- Version 2 of text-input-v3 applies the cursor rectangle on the next surface commit, so moving the caret must always
  produce a frame. Umbriel offers version 1 today; both must work.
- The UI thread never calls `wl_surface.commit` on a window that has a swapchain.

Present mode is `MAILBOX`, paced by frame callbacks, so a hidden window cannot block the render thread. The NVIDIA
driver on the development machine offers it on Wayland, along with premultiplied alpha. If only `FIFO` exists, a frame
is presented only after its frame callback arrived, for the same reason.

## Text input and surrounding text

### Portable interface

Wayland pushes a snapshot of the text, while Windows (TSF), macOS (`NSTextInputClient`) and Android
(`InputConnection`) ask for ranges on demand. The interface is therefore a document the platform can query, and the
Wayland backend builds its snapshot from it:

```cpp
class TextInputClient {
 public:
  virtual ~TextInputClient() = default;

  virtual std::size_t length() const = 0;
  virtual std::string GetText(TextRange range) const = 0;        // without the preedit
  virtual Selection selection() const = 0;                      // cursor and anchor
  virtual Rect GetCaretRect(std::size_t offset) const = 0;      // in window coordinates
  virtual InputTraits traits() const = 0;                       // purpose, hidden, sensitive, multiline
  virtual void ApplyEdit(const TextInputEdit& edit) = 0;        // one atomic edit
};
```

All offsets are UTF-8 bytes, which is what Wayland uses. Backends that need UTF-16 convert at their own edge.

### Rules for the Wayland backend

1. Collect events until `done`, then apply in the order the protocol gives: remove the preedit, delete surrounding
   text, insert the commit string, compute the surrounding text to send, insert the new preedit, place its cursor.
2. One `done` is one undo step and one change notification.
3. Delete lengths apply to the real document in bytes, around the cursor and excluding the selection. They are clamped
   to the document and to code point boundaries, never converted through an old snapshot.
4. After `done`, send new state only if the serial equals the number of commits sent. Otherwise apply the edit and wait
   for a matching `done`. Skip a commit that would repeat the previous state, or client and input method can loop.
5. Report every change to text, cursor or selection: typing, Backspace, paste, undo, clicks, and `Signal::set` from the
   app. Changes that did not come from the input method carry the cause `other`.
6. Report at once, in the same event dispatch, not with the next frame.
7. Send surrounding text for an empty field too. The protocol reads a missing value as "not supported", possibly until
   the field is enabled again.
8. Send at most 4000 bytes, cut at grapheme boundaries around the cursor. A longer selection has its anchor clamped to
   the edge of the window.
9. The preedit is never part of the surrounding text. A click or focus change ends the composition.
10. Password fields send purpose `password` with the hidden and sensitive hints, and no surrounding text.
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

The state machine has no Wayland dependency, so unit tests feed it event sequences. A scripted input method client in a
nested compositor tests the real protocol path. fcitx5 with a Vietnamese input method in each of its modes is a manual check per release.

## Text rendering

- Itemise by script, direction and font; shape with HarfBuzz; break lines with libunibreak.
- Glyphs are rasterised at the physical scale (so 1.25 is sharp) into an atlas, with grayscale antialiasing and
  subpixel horizontal positions. No LCD subpixel antialiasing.
- Shaped runs are cached by text, font and size.
- Caret movement and deletion work on grapheme clusters, so decomposed Vietnamese text behaves as one letter.

## Room for other platforms

These cost little now and are expensive to add later:

- The platform owns the event loop. The core uses only `Post` and timers. Watching file descriptors is in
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
| 3 | Signals, layout, focus, `Text`, `Button`, `Column`, `Row`, `Scroll` | The example above runs, apart from `TextField`; ASan and UBSan are clean |
| 4 | `TextField`, clipboard, undo, input method | Every regression test passes; the input method works in all its modes |
| 5 | `ListView`, `Checkbox`, `Switch`, `Select` with popup, dialog, light and dark theme | A sample settings app uses all of them |

### Budgets

Targets, not measurements. Checked from milestone 1 on the development machine:

- Clean debug build of the library: under 30 s.
- Rebuild after changing one app file: under 2 s. Compiling the stub example above takes about 0.8 s without linking.
- An idle window uses no CPU and submits no frames.

Measured at milestone 1 (RTX 4050, driver 620.85, debug build): clean build 5.4 s, rebuild 1.7 s with linking, idle
window 0 CPU ticks in 1.5 s. While resizing at scale 1.25 and 144 Hz, frames were 6.9 ms apart (median, 10.6 ms at
worst), and every configure was answered about one frame later.

## Risks

- **Vulkan start-up time and memory** may be high for a small utility. Milestone 1 measured 130 to 160 ms
  from start to the first frame shown (240 to 580 ms with cold caches) and 111 MiB of peak memory, the driver included.
  About 35 ms and 41 MiB of that is the Vulkan loader opening every installed driver. An app must not choose a driver
  for its user, but `VK_LOADER_DRIVERS_SELECT='*nvidia*'` in the environment avoids it, at the price of hiding all other
  GPUs and lavapipe. Video memory is 17 MiB for the 640x400 demo. If it is unacceptable, an OpenGL ES backend fits behind the same renderer interface.
- **Compositors without server-side decorations** (GNOME) need a title bar drawn by mimikit. Umbriel does not, so v1
  only requests server-side decorations and records the gap.
- **Swapchain resizing** can show a stale frame or stutter while dragging. Milestone 1 tests this first.
