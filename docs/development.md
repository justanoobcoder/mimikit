# Development

The toolchain only exists in the flake dev shell. The everyday commands are in [CLAUDE.md](../CLAUDE.md#commands).

Meson remembers the dev shell it was set up in: after a change to the flake's dependencies, delete `build` and set it up
again.

## API reference

```sh
nix develop -c ninja -C build api-docs    # then open build/api-docs/html/index.html
```

Doxygen makes it from the public headers, with [usage.md](usage.md) as its first page. The headers keep their plain `//`
comments: `docs/doxygen_filter.py` turns them into those that Doxygen reads. For that,

- a comment stands right above its declaration, or after it on the same line; one with a blank line below it describes
  the file;
- an example is indented by three spaces after the `//`, with an empty `//` line above it.

A warning of Doxygen fails the target. Only the dev shell has Doxygen; without it Meson leaves the target out.

## Asserts

Asserts are on in the `debug` build type, the default, and in `debugoptimized`. `b_ndebug=if-release` turns them off in
`release` and in `plain`, which Nix packages use, so `nix build` also runs the tests without them. A test that expects
an abort checks what happens instead there, under `#ifdef NDEBUG`.

## Tests

| Test | Covers |
|---|---|
| `unit` | Geometry, scaling, the task queue, grapheme and word boundaries, folding for a search and type-ahead, font lookup, shaping, text layout, text editing and undo, image decoding, the text-input state machine, glyph rasterizing and packing, `Window`, `RenderThread` and `AppCore` on a fake platform and renderer, signals, props, widgets, layout, focus, `If` and `For`, scrolling, long lists, reordering, dialogs, checkboxes, switches, selects, popups, context menus, text fields and background jobs |
| `wayland` | The Wayland backend against a small server in the test (`tests/fake_compositor.hpp`), never the running compositor, and the color scheme and the file dialogs against a fake portal on a bus of its own |
| `vulkan_renderer` | Pixels drawn without a window, and golden images of text, controls and pictures, on lavapipe, with validation; any validation message fails the test |
| `includes` | Which headers each module may include |

The dev shell and the Nix package set `MIMIKIT_TEST_ICD` to lavapipe's driver file, so that the pixels are the same
everywhere. Without it the tests use the GPU. They also set `MIMIKIT_TEST_FONTS` to a directory with the fixed fonts the
text tests use, never the installed ones.

The tests of the color scheme and the file dialogs (`tests/private_bus.hpp`) start a `dbus-daemon` of their own in a
temporary directory and point `DBUS_SESSION_BUS_ADDRESS` at it. The other tests in `wayland` point it nowhere, so none
reaches the session bus.

### Golden images

`tests/golden_test.cpp` draws whole paragraphs, a few strokes and pictures, cards, a dragged row, checkboxes, switches,
sliders, progress bars and scrollbars, and compares them with the PPM files in `tests/golden`, at scale 1 and 1.25. A
new version of FreeType, HarfBuzz or a test font may change them. After looking at the new pictures, update them:

```sh
nix develop -c env MIMIKIT_UPDATE_GOLDEN=1 meson test -C build vulkan_renderer
```

A failing test writes the picture it got to the temporary directory and prints its path.

## Sanitizers

```sh
nix develop -c meson setup build-asan -Dwerror=true -Db_sanitize=address,undefined -Db_lundef=false
nix develop -c meson setup build-tsan -Dwerror=true -Db_sanitize=thread -Db_lundef=false
```

Then `meson test -C <directory>`. Run both after touching threads, lifetimes or the Wayland or Vulkan backends.

ThreadSanitizer does not see synchronization inside libraries built without it. That is why `tests/tsan.supp` names
lavapipe and its LLVM, and why the code waits on condition variables instead of `std::latch`, whose last read can happen
inside libstdc++.

## Validating an app

`App` turns nothing on itself. The Vulkan loader can add the validation layer to any app, which then prints its
messages to stdout, where the layer is installed, as in the dev shell:

```sh
VK_LOADER_LAYERS_ENABLE=VK_LAYER_KHRONOS_validation VK_LAYER_VALIDATE_SYNC=1 \
  VK_LAYER_SYNCVAL_SHADER_ACCESSES_HEURISTIC=1 ./app
```

## The demos

`demo/hello`, `demo/form`, `demo/settings`, `demo/preferences`, `demo/files`, `demo/gallery`, `demo/inbox` and
`demo/mail_settings` are apps written with the public headers only, and are linked like one. They have no options,
except that `demo/files` takes the directory to start in and `demo/gallery` the one whose pictures it shows; see
[validating an app](#validating-an-app). The other two use the internals.

`demo/boxes` and `demo/text` show what no test covers yet: presenting to a real window. On exit they print the number of
frames, the peak memory and the CPU time. `demo/text` uses the installed fonts, and also prints how long loading the
font configuration and the first layout took. These two take the same options:

- `--animate` draws continuously. Without it the window must go idle after a few frames.
- `--validate` turns on the Vulkan validation layer with synchronization checks. It must print nothing.
- `--seconds=N` quits by itself.

Resize the window, hide it on another workspace, and change the output's scale. `WAYLAND_DEBUG=client` shows every
request with its time, which is how frame pacing was measured.

To leave the desktop alone, run the demo in a headless Umbriel of its own:

```sh
dir=$(mktemp -d) && touch "$dir/umbriel.toml"
nix develop -c env -u WAYLAND_DISPLAY -u DISPLAY -u UMBRIEL_SOCKET -u DBUS_SESSION_BUS_ADDRESS \
  XDG_RUNTIME_DIR="$dir" XDG_STATE_HOME="$dir/state" WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 \
  umbriel -c "$dir/umbriel.toml" \
  -s './build/demo/boxes --animate --validate --seconds=5; umbriel msg session-quit skip-confirmation'
```

Every part of the isolation matters. With the session's D-Bus address or runtime directory, Umbriel publishes its own
`DISPLAY` and `UMBRIEL_SOCKET` to the real session, and programs started there afterwards look for a compositor that is
gone. Without the empty configuration it also runs your autostart programs again.

Try `demo/settings` at scale 1 and 1.25: open a `Select` with a key and with a click, and the one at the bottom of the
fonts, which opens upwards; close it with Escape, a click beside it and a click into another app; hold the arrow keys in
the list of 10,000 fonts; switch between light and dark.

Try `demo/preferences` at scale 1 and 1.25, light and dark: the columns of the tables must line up with their headings.
Type Vietnamese into a row and scroll it out of view and back, add and remove rows, record a shortcut, one that the
compositor uses too, and give a recording up with Escape, Tab and a click elsewhere.

Try `demo/gallery` on a directory with large photos, SVGs and a broken file: scroll fast with the wheel and by dragging
the scrollbar, change the size of the thumbnails, resize the window, rest the pointer on the buttons, and open the menu
while a tooltip shows. Once everything is decoded it must be idle.

Try `demo/inbox` at scale 1 and 1.25: `/` goes to the search from anywhere, a list too, also held down, and is a letter
once there; Ctrl+N opens a dialog; the arrow keys pass over the headings; the pointer is a hand over buttons and rows,
and an arrow over headings, the scrollbar and disabled buttons. Scroll its 568 messages with the wheel, a touchpad, the
scrollbar, Page Down and End; every fifth of the older ones is long enough to scroll beside the list too. The wheel must
glide, and the touchpad follow the fingers. The scrollbars must fade a second after the pointer and the focus have left
their view; the choice at the left says when they are shown.

In that dialog, "To" has the focus at first. Type Vietnamese into the message over several lines, let it wrap and
scroll, and correct a word across a line break. Ctrl+Enter and Ctrl+Shift+Enter close the dialog from every field and
throw the draft away; the cross and Escape keep it for the next time. "Cc Bcc" adds two lines, for which the dialog gets
higher as long as the window has room.

Try `demo/mail_settings` at scale 1 and 1.25: the corners of the sidebar must follow those of the dialog, and the lines
between the rows are one pixel wide, or two at places at scale 1.25. Choose with the pointer and with Tab and the arrow
keys. Export, change some settings and import the file again; cancel both dialogs; import a file that is something else;
scroll and click while a dialog is open. The dialog must open over the window. A fake portal cannot show that, so do it
with the portal of the desktop.

On its page "Accounts", drag the accounts by their handles: the others must slide out of the way, and the dragged one is
over everything, the sidebar too. Drop one far away, give a drag up with Escape, which must not close the dialog, and
move one with Alt and the arrow keys. One held at the top or bottom edge of the page scrolls it, up to the end of
the list.

## Input methods

Try `demo/form` with fcitx5 and a Vietnamese input method, in each of its modes, at scale 1 and 1.25: `chaof`, `xin chaof`, `lax` then `s`, a
tone added after a space and a Backspace, a click elsewhere in the middle of a word, undo and paste.
`WAYLAND_DEBUG=client` shows what the field reports, and the log of the input method what it makes of it.

This can be scripted in the headless compositor above, with fcitx5 under `dbus-run-session` and its own `HOME`:

- Type with one virtual keyboard (`zwp_virtual_keyboard_v1`) with the `us` layout that lives as long as the session.
  `wtype` makes a new one for every call, whose first key is already held when the window gets the keyboard, so the app
  only sees its release. The input method also needs a keyboard when it starts, or its Virtkey mode is off.
- Wait 300 ms after a click before typing. Before that the input method does not notice that the caret has moved.
- Keep the path of `XDG_RUNTIME_DIR` short, or `umbriel msg` cannot connect and the session never quits.
