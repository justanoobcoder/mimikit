# Development

Development happens in the flake dev shell. It has the tools, and the fonts and drivers that the tests need. To only
build the library without Nix, see [Building](building.md).

```sh
nix develop -c meson setup build -Dwerror=true      # once
nix develop -c meson compile -C build
nix develop -c meson test -C build
nix develop -c ninja -C build clang-format
nix develop -c ninja -C build clang-tidy
nix develop -c ninja -C build api-docs              # then open build/api-docs/html/index.html
```

After a change to the dependencies in the flake, delete `build` and set it up again.

## Tests

| Test | What it covers |
|---|---|
| `unit` | Everything that needs no window system or GPU, on a fake platform and renderer |
| `wayland` | The Wayland backend against a small server in the test, and the portal and accessibility against fake ones on buses of their own |
| `vulkan_renderer`, `opengl_renderer` | The same pixels and golden images on each renderer, on Mesa's CPU drivers with validation; any validation message fails |
| `renderer_internals` | What only one of the renderers has |
| `testing` | The library for the tests of apps, used as an app does |
| `inbox` | The demo `inbox`, as an example of such tests |
| `todo` | The demo `todo`, as an example of tests of logic without a window |
| `includes` | Which headers each module may include |

The tests never touch the running compositor or the session bus. The dev shell gives them fixed fonts
(`MIMIKIT_TEST_FONTS`), lavapipe (`MIMIKIT_TEST_ICD`) and llvmpipe (`MIMIKIT_TEST_EGL_VENDOR`), so the pixels are the
same everywhere.

### Golden images

`tests/golden_test.cpp` compares pictures with those in `tests/golden`. A failing test writes the picture it got to the
temporary directory and prints the path. Look at the new pictures, then update them with Vulkan. OpenGL must match the
same ones:

```sh
nix develop -c env MIMIKIT_UPDATE_GOLDEN=1 meson test -C build vulkan_renderer
```

### Sanitizers

Run both after a change to threads, lifetimes or the Wayland, Vulkan or OpenGL backend:

```sh
nix develop -c meson setup build-asan -Dwerror=true -Db_sanitize=address,undefined -Db_lundef=false
nix develop -c meson setup build-tsan -Dwerror=true -Db_sanitize=thread -Db_lundef=false
nix develop -c meson test -C build-asan
nix develop -c meson test -C build-tsan
```

ThreadSanitizer does not see synchronization inside libraries built without it. So `tests/tsan.supp` names Mesa, and
the code uses condition variables instead of `std::latch`.

### Asserts

Asserts are on in debug builds and off in `release` and `plain`, which Nix packages use. A test that expects an abort
needs `#ifdef NDEBUG`.

## API reference

Doxygen makes it from the public headers, with [usage.md](usage.md) as the first page. Its warnings are errors. The
headers have plain `//` comments, which `docs/doxygen_filter.py` converts:

- A comment stands right above its declaration, or behind it on the same line.
- A comment with a blank line below it describes the file.
- An example is indented by three spaces after the `//`, with an empty `//` line above it.

## Demos

Each has a directory of its own in `demo` and shows one or a few things. The programs are in `build/demo`.

| Demo | Shows |
|---|---|
| `hello` | The smallest app |
| `buttons`, `menus`, `choices`, `sliders`, `text_fields`, `rich_text`, `images` | One kind of widget each |
| `layout`, `panels` | How widgets are placed, panels that hide or can be resized |
| `list`, `reorder`, `swipe` | A long list, rows to drag, rows to swipe with a toast to undo |
| `dialog`, `popover`, `suggestions` | What opens over the window, and a field that completes what is typed |
| `fade` | Controls that hide while the pointer rests |
| `shortcuts`, `windows`, `file_dialogs`, `background` | Keys and zoom, a second window, files from the desktop, work on another thread |
| `form` | A form |
| `todo` | A list of tasks whose logic is apart from its widgets |
| `settings`, `preferences` | A small settings window with pages, a whole settings app with tables that checks, saves and reverts |
| `inbox`, `mail_settings` | A mail window, its settings dialog with sorting by dragging and file dialogs |
| `compose` | A message window with suggestions, a popover, an undo toast, dropped files and a second window |
| `themes` | A page to choose the colors of the app, as a template |
| `files DIR`, `gallery DIR` | A file browser with background jobs, an image browser |
| `video` | A grid of videos, with frames from another thread |
| `player` | Controls over a video that fade out while the pointer rests, a timeline, a button to hold, a menu with a check mark |
| `boxes`, `text` | The internals, without widgets |

`boxes` and `text` print the number of frames, the peak memory and the CPU time when they end. Their options:

- `--animate` draws all the time. Without it, the window must go idle after a few frames.
- `--opengl` draws with OpenGL instead of Vulkan.
- `--validate` turns on the Vulkan validation layer, or the debug output of OpenGL, which must print nothing.
- `--seconds=N` quits after N seconds.

`boxes` and `text` use Vulkan without `--opengl`. The other demos, like any app, use OpenGL, or Vulkan with
`MIMIKIT_RENDERER=vulkan`, which can be validated through the Vulkan loader:

```sh
MIMIKIT_RENDERER=vulkan VK_LOADER_LAYERS_ENABLE=VK_LAYER_KHRONOS_validation VK_LAYER_VALIDATE_SYNC=1 \
  VK_LAYER_SYNCVAL_SHADER_ACCESSES_HEURISTIC=1 ./app
```

### In a private compositor

This runs a demo in a headless Umbriel and leaves the desktop alone:

```sh
dir=$(mktemp -d) && touch "$dir/umbriel.toml"
nix develop -c env -u WAYLAND_DISPLAY -u DISPLAY -u UMBRIEL_SOCKET -u DBUS_SESSION_BUS_ADDRESS \
  XDG_RUNTIME_DIR="$dir" XDG_STATE_HOME="$dir/state" WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 \
  umbriel -c "$dir/umbriel.toml" \
  -s './build/demo/boxes --animate --validate --seconds=5; umbriel msg session-quit skip-confirmation'
```

Keep every part of it. With the session's D-Bus address or runtime directory, Umbriel would publish its own display to
the real session. Without the empty configuration, it would run your autostart programs again.

### With a real accessibility bus

Assistive technology finds an app through a launcher, a second bus and a registry, all from `at-spi2-core` in the dev
shell. Run them on a session bus of their own, never on that of the desktop:

- Start `dbus-daemon` with its own configuration and socket, and set `DBUS_SESSION_BUS_ADDRESS` to it.
- Give everything its own `XDG_RUNTIME_DIR` and `HOME`, set `GSETTINGS_BACKEND=memory`, and unset `DISPLAY`. Otherwise
  the launcher replaces the socket, the setting and the X11 property of the desktop.
- Start `libexec/at-spi-bus-launcher` with `ATSPI_DBUS_IMPLEMENTATION=dbus-daemon`, as dbus-broker starts the registry
  through systemd.
- Accessibility is on as soon as a client listens to an event, for example through
  `atspi_event_listener_register` of libatspi.

`busctl --user call org.a11y.Bus /org/a11y/bus org.a11y.Bus GetAddress` prints the address of the second bus, and
`busctl --address=ADDRESS` looks at the app there.

## Checks by hand

Do these at scale 1 and 1.25, and in light and dark, after a change that may affect them. `WAYLAND_DEBUG=client` shows
every request with its time. An idle window must use no CPU.

| Demo | Check |
|---|---|
| `boxes --validate`, also with `--opengl` | Resize it, hide it on another workspace, change the scale |
| `player`, also with Vulkan | Play with P and let the pointer rest: the controls fade out as one, in fullscreen (F11) together with the pointer, and a move brings them back. They stay while the menu is open. Hold the rewind button, slide off it and let go elsewhere, also in another app: the time then goes on or stands still. Paused, nothing uses the CPU |
| `settings` | Open a `Select` by key and by click, also at the bottom of the window. Close it with Escape, a click beside it and a click into another app. Hold an arrow key in the long list |
| `form`, on a compositor without xdg-decoration, such as Mutter | Move the window by its title bar, resize it by each edge and corner, and make it as small as it gets. Double click the bar, minimize, maximize and restore it, and open the window menu with the right button. Type with a preedit and close the window |
| `preferences` | Table columns line up. A row keeps its text when it is scrolled away while you type in it. Record a shortcut, one that is taken, and give one up with Escape and Tab. Edit a word in its row, and add a replacement: its field has the focus. Save a wrong delay, and revert. Close the window with unsaved changes. Open the link |
| `compose` | Type a recipient, go through the suggestions with Up and Down, take one with Enter, Tab and a click, and close them with Escape: the focus stays in the field. Backspace in the empty field takes the last one away. Open "Gửi sau", type in it, and close it with Escape and a press beside it. Send, and undo with the toast; rest the pointer on it. Attach files with the button and by dragging them from a file manager, one that is refused too (a link or text), and open one. Copy the recipients and paste them into another app. Press "Viết thư" in the main window while the message is open: it comes to the front. Close the main window first. Close the window with a draft. All of that with Vietnamese typing, see below |
| `gallery` | Use a directory with large photos, SVGs and a broken file. Scroll fast, resize, open the menu while a tooltip shows |
| `inbox` | Hide the sidebar with its button, bring it out at the left edge, and pin it again. Drag the lines beside the list and the sidebar, also in a small window, and double-click them. `/` goes to the search, also in a hidden sidebar. The wheel glides, the touchpad follows the fingers. Write a message over several lines, and send it with Ctrl+Enter. Drag over the text of a message, also past the edge of the view, copy it and paste it with the middle button. Swipe a message with the pointer and with the touchpad, a little, far, and back before letting go. Scroll straight after a swipe. Select several messages with Ctrl and Shift, pick Done in the menu of one, and Undo. Reload: a streak runs along the line below the toolbar and always ends at its right. Zoom with Ctrl and +, - and 0: everything stays sharp, a floating window grows when it gets too small if the compositor lets it, and the candidates of an input method stay at the caret |
| `themes` | Choose each theme and set by click and with the arrow keys: the whole window follows. In Custom, change each color by a dot and by its hex code, also a wrong one, for light and dark, and start from another set |
| `mail_settings` | Drag accounts, also to the edge of the page. Escape gives a drag up and does not close the dialog. Export and import a file with the real portal. Drag the mail text size on the Appearance page: the list behind the dialog follows |

### Input methods

Try `demo/form` and `demo/compose` with fcitx5 and a Vietnamese input method, in each of its
modes (with a preedit, with surrounding text):

- `chaof`, `xin chaof`, `lax` then `s`
- a tone added after a space and a Backspace
- a click elsewhere in the middle of a word
- undo and paste

To script this in the private compositor, run fcitx5 under `dbus-run-session` with its own `HOME`, and:

- Type with one virtual keyboard that lives as long as the session. `wtype` makes a new one for each call, and the app
  then misses its first key.
- Wait 300 ms after a click before typing, or the input method does not notice that the caret has moved.
- Keep the path of `XDG_RUNTIME_DIR` short, or `umbriel msg` cannot connect.

## CI

`.github/workflows/ci.yml` runs in the dev shell on every push to `main` and every pull request, unless only Markdown
other than `docs/usage.md` and `docs/testing-apps.md` changed:

| Job | Runs |
|---|---|
| Format | `clang-format-check` and `nix fmt -- --check` |
| API reference | `api-docs`, so that a warning of Doxygen fails |
| clang-tidy | Makes only the generated headers and shaders, then `clang-tidy` |
| Build and test | A debug and a release build with warnings as errors, and all tests |

## Releasing

1. Set the version in `meson.build` and `nix/package.nix`. In `CHANGELOG.md`, rename `## Unreleased` to the version
   (`## 0.2.0`) and start a new empty `## Unreleased` above it. A breaking change needs a new minor version before 1.0,
   as the soname only has that. Commit, push, and wait for CI.
2. Tag the commit and push the tag: `git tag -m v0.2.0 v0.2.0 && git push origin v0.2.0`

`.github/workflows/release.yml` then checks that the tag, both versions and the changelog agree, and publishes a
GitHub release with the entries of the changelog. It runs CI first only if the commit has not passed it on `main` yet.
Versions before 1.0 are marked as pre-releases. There are no binary packages; GitHub adds the source.
