# Design

What mimikit wants to be, and why it is built the way it is. How the code works is in
[architecture.md](architecture.md), what is missing in [known-issues.md](known-issues.md).

## Goals

1. **Light builds**: an app compiles only its own code, against thin headers and a shared library.
2. **Correct text input**, with surrounding text, for input methods such as fcitx5.
3. **A responsive UI thread** that never waits for the GPU or the compositor.
4. **Portable**: a new platform is a new directory, not a rewrite. Linux on Wayland comes first.

The first target is utility apps: forms, lists, settings, dialogs.

Not goals for v1: X11, rich text editing, layer-shell, video decoding and playback, CSS themes, a C ABI, a stable
API. A `Video` widget shows frames an app decodes and pushes, but the library decodes none itself and plays no audio.

## Decisions

| Topic | Choice | Why |
|---|---|---|
| Language | C++23, Meson, no modules | Tools support modules unevenly |
| Library version | The soname has the minor version until 1.0, such as `libmimikit.so.0.1` | Each minor version may break the ABI, and an app must not load one it was not built for |
| Errors | `std::expected`, no exceptions, no RTTI | The code style asks for it, and failures show in the type |
| UI style | Declarative, built once, updated by signals | No tree diff, and state and UI cannot drift apart |
| Layout | Own rows and columns | Only a small subset of flexbox is needed |
| GPU | OpenGL ES 3.0 through EGL | Starts faster and takes less memory than Vulkan, see [Budgets](#budgets), and runs on old GPUs. ES 3.0 has the instancing the renderer needs, and runs on more devices than desktop OpenGL 3.3 |
| Second renderer | Vulkan 1.3, where OpenGL does not run on the GPU, or on request | Fits a render thread, runs on other platforms |
| Text | HarfBuzz, FreeType, FriBidi, libunibreak | Portable, unlike Pango, and nothing heavy to compile |
| Fonts, keys | fontconfig and libxkbcommon, inside the Linux backends | Each platform has its own |
| Images | libpng, libturbojpeg, libwebp; own GIF decoder and SVG renderer | Small libraries. For SVG, librsvg would bring GLib, Cairo and Pango, and lunasvg can hang or crash on a file, also on an ordinary icon |
| Color scheme, less motion, file dialogs, links | The desktop portal, over sd-bus | Shared by all desktops, works in a sandbox, no GLib |
| Accessibility | AT-SPI written over sd-bus | `atk-bridge` would bring GLib, and AccessKit is Rust |
| Accessible tree | The whole tree is read after a change and compared with the last one | Widgets report no changes, any platform can use it, and it costs nothing while nobody reads it |
| Dialogs, popovers, tooltips | Drawn in the window | The same everywhere, and a tooltip leaves the popup its place |
| Light and dark | Colors are picked while painting | A new theme only repaints |
| Title bar | The compositor's where it draws one, else mimikit's own | Windows then look like the others there; GNOME draws none |
| Video | The app decodes, and each frame is drawn as a new picture | No codecs in the library, and nothing new in the renderers. A new texture for each frame is cheap enough, see [Budgets](#budgets) |

## Layers

```
app code
   |
ui            widgets, layout, focus
   |
reactive      signals
text, image   shaping, editing, decoding
scene         the list of things to draw
   |                         |
platform (interface)     renderer (interface)
   wayland, linux            vulkan, opengl
```

`tests/check_includes.py` checks these rules:

- Public headers include only the standard library and each other.
- Wayland, Vulkan, OpenGL, fontconfig and sd-bus headers stay in their backend.
- The headers of the text libraries stay in `src/text`, those of the image libraries in `src/image`.
- `core`, `ui`, `text`, `reactive`, `scene` and `image` do not know the platform or the renderer.

The renderer takes a whole list of things to draw, not buffers and pipelines, so a backend only has to draw a few
shapes.

## API choices

- A `Signal` is a cheap shared handle, so a lambda can capture it by value and nothing dangles.
- Reading a signal returns a copy, for the same reason.
- Structure only changes where the app says so: `If`, `For`, `ListView`.
- `Prop<T>` takes a value, a signal, a computed or a function, so every option can be fixed or follow something.
- Tests of apps find widgets by role and name, as assistive technology does, and not by an id for tests: that needs
  nothing from the app, and shows what lacks a name. What fails goes to a handler, so that no test framework is
  needed.
- `Prop<T>` and `ThemedColor` have implicit constructors, or `.label = "Clear"` would not compile. `Signal<T>` holds a
  `std::shared_ptr`, as widgets and callbacks share it in no fixed order. These are the exceptions to the code style.

## Look and accessibility

**The standard is WCAG 2.2, level AA.** It is written for the web, but its numbers fit an app as well. What it means for
a widget:

- Text has a contrast of at least 4.5 to what is behind it, in every state but disabled. Large text (from 24 pixels, or
  about 19 if bold), icons and marks that tell what a control is or its state have at least 3.
- What is clicked is at least 24 by 24 pixels.
- Everything works with the keyboard, and the focus can be seen.
- Color is never the only thing that tells something.
- What is dragged can also be moved with single clicks.
- What appears under the pointer, such as a tooltip, stays while the pointer moves onto it.

`tests/theme_test.cpp` checks the contrast of the themes: a new color, or an old one in a new place, gets a check there.
What falls short is in [known-issues.md](known-issues.md#contrast-and-size).

**The look leans towards Apple's**, after its Human Interface Guidelines: calm surfaces, round corners, one accent
color, and little decoration around the content. It is a direction for new widgets and not a copy:

- Where the two conflict, WCAG wins.
- Behavior follows what users of a Linux desktop know, such as the shortcuts with Ctrl.
- Fonts, icons and artwork of Apple are not used, as their licenses do not allow it here.

## Text input and surrounding text

The interface is a document that the platform can query, `TextInputClient`. Wayland pushes a snapshot of the text, while
Windows, macOS and Android ask for ranges, and this fits both.

### Rules for the Wayland backend

Each rule prevents a bug seen in a real app.

1. **Order.** Collect events until `done`, then apply them in the order of the protocol: remove the preedit, delete
   surrounding text, insert the commit, insert the new preedit, place its cursor.
2. **One edit.** One `done` is one change, which undo never splits.
3. **Delete lengths** are bytes of the real document around the cursor or the selection, cut to code point boundaries.
   Never convert them through an old snapshot.
4. **Serial.** Send new state after a `done` only if its serial equals the number of commits. Otherwise apply the edit
   and wait for the next `done`, or for a change by the user or the app. Never repeat a commit without a change.
5. **Report every change** to text, cursor or selection, whoever made it. One that did not come from the input method
   has the cause `other`. As fcitx5 ignores the cause, reset it if this ended a composition: `disable`, `commit`,
   `enable` with the whole state, `commit`.
6. **At once**: in the same event dispatch, not with the next frame.
7. **Empty fields** send surrounding text too. Without it, the field counts as not supporting it.
8. **At most 4000 bytes**, cut at grapheme boundaries around the cursor.
9. **The preedit** is never part of the surrounding text. A click or a change of focus ends the composition. After an
   `enter`, send `disable` first if the last window was left enabled.
10. **Passwords** send the purpose `password`, the hints for hidden and sensitive text, and no surrounding text. Fields
    of several lines send the hint `multiline`. Fields of digits turn no input method on: one without a
    preedit replaces "a" by "á" with a deletion of its own, which would take a digit, as the "a" was refused.
11. **One queue** for keys and text input, in the order they arrive.

### Bugs behind the rules

Each has a regression test.

| Seen in | Symptom | Rules |
|---|---|---|
| Apps without delete support | `chào` becomes `chaoào` | 1, 3 |
| Firefox (GTK3) | `lã` + `s` becomes `á` | 3 |
| Firefox | The surrounding text is one step behind the screen | 5, 6 |
| Brave | Backspace, paste and undo are not reported | 5 |
| Slow apps | `xin chào` becomes `xin ch` | 11 |
| A click elsewhere in the middle of a word | The wrong text is deleted | 5, 9 |

## Room for other platforms

No code is written for other platforms yet, but these keep the way open:

- The platform owns the event loop. The core only needs `Post` and timers.
- Pointer events have a kind (mouse, touch, pen) and an id.
- Popups are described by an anchor, not by screen coordinates.
- Lengths are logical pixels; only the renderer sees physical ones.
- The accessible tree of a window says nothing of AT-SPI: see `src/core/accessibility.hpp`.

What another platform has to replace outside of `src/platform`: `clock_gettime` of POSIX in
`src/image/animation_player.cpp`, for the CPU time of a thread.

## Budgets

Measured on the development machine (RTX 4050), with a debug build unless it says otherwise.

| What | Limit | Last measured |
|---|---|---|
| Clean build of the library | 30 s | 23 s |
| Rebuild of a small app, with linking | 2 s | `demo/form` 2.0 s, `demo/hello` 1.7 s |
| CPU and frames of an idle window | none | none |

Without a limit:

| What | Measured |
|---|---|
| Start to the first frame, with Vulkan | 130 to 160 ms, 240 to 580 ms with cold caches |
| Peak memory, with Vulkan | about 125 MiB, of which the Vulkan loader takes 41 MiB for opening every installed driver |
| The renderers compared (release), with `demo/text` in a headless compositor | first frame after 66 ms with OpenGL and 111 ms with Vulkan; peak memory 73 and 88 MiB |
| CPU time of an animation (release), with `demo/boxes --animate` | about 4% of a core with either renderer |
| CPU time of 4 streams of 1920 x 1080 at 25 frames a second, each in a `Video` of about 340 x 330 (release) | the UI thread 1% of a core, the render thread 5% with OpenGL and 12% with Vulkan, and the thread that pushes about 15%, computed from the 1.5 ms that `PushFrame` takes alone |
| Video memory of a window without images, with Vulkan | 11 MiB; not measured with OpenGL |
| Scrolling a `ListView` of 100,000 rows (release) | under 0.02 ms per frame |
| Accessibility, for each change that is told, at most every 50 ms (release) | 0.01 ms with 60 nodes, 1.7 ms with 6000 |
| A letter typed into a `TextArea` (release) | under 0.1 ms with 10 KB of text, up to 0.45 ms with 1 MiB |

**Tried and dropped**, as the gain was too small:

- Keeping the texture of an animation for its next frame: 3% of the CPU time of the animation.
- Keeping the format and present mode of a swapchain: 0.4 ms per resize on lavapipe, nothing on NVIDIA.
- Compiling the usual `Signal` types in the library, or doing without `std::make_shared`: 2 to 5% of the build time.

## Risks

- **OpenGL as the default was only measured on NVIDIA.** On Intel and AMD it may not be the lighter one. If so, change
  the order in `ChooseRenderer`.
