# Testing an app

`<mimikit/testing.hpp>` runs the windows of an app inside a test. There is no window system and nothing is drawn, so
the tests also run on a server, and a click takes well under a millisecond. It is a library of its own, `mimikit-testing`
for pkg-config, and the app itself does not need it. It works with any test framework; the examples use doctest.

```meson
test('ui', executable('ui_tests', 'ui_test.cpp', 'main_window.cpp',
                      dependencies: [dependency('mimikit-testing'), dependency('doctest')]))
```

```cpp
#include <mimikit/mimikit.hpp>
#include <mimikit/testing.hpp>

using namespace mimikit::testing;

TEST_CASE("a new item is added by Enter") {
  TestApp test = *TestApp::Create({.on_failure = [](const Failure& f) { FAIL_CHECK(f.message); }});
  OpenMainWindow(test.app());  // Code of the app.
  const TestWindow window = test.window();
  window.Click({.role = mimikit::Role::kTextField, .name = "New item"});
  window.Type("Milk\n");
  CHECK(window.Has({.role = mimikit::Role::kListItem, .name = "Milk"}));
}
```

So that a test can open a window, give the app a function that takes the `App&` and opens it, and call that from `main`
too. `tests/todo_test.cpp` tests the window of the demo `todo` this way.

Logic that is [apart from the widgets](usage.md#separating-logic-from-widgets) needs no window and no `TestApp`: call it
and `Peek` at its signals, as the same file does.

## Finding widgets

A `Query` names a widget as a screen reader does: by its role and its name. A button is called by its label, and
something without a text by its `accessible_name`. So a widget that a test cannot name is one that a blind user cannot
find either.

- `Has` and `All` look, `Get` returns the one that matches, with its text and states.
- `Within` looks only in one place, such as a dialog or a row.
- `Tree` returns all there is. Print it while writing a test.
- Rows of a `ListView` far out of view do not exist: scroll there first.

## Using them

`Click`, `Drag`, `Type`, `Press` and the others go the same way as the input of a user. What a user could not reach is
a failure: a disabled button, or one behind a dialog. `Compose` and `Commit` write as an input method does.

What lasts for as long as something is held is tested in two steps: `HoldMouse` and `ReleaseMouse`, or `HoldKey` and
`ReleaseKey`. `MoveMouse` moves the mouse a little from where it is, also in between, and `LeaveMouse` out of the window:

```cpp
window.HoldMouse({.name = "Rewind"});
test.Advance(2s);
window.ReleaseMouse();
```

A call that cannot be done tells `TestOptions::on_failure` what is wrong, with all that the window has. Without
`on_failure`, it is printed and the process ends. The handler must not throw: use `FAIL_CHECK`, not `FAIL`.

A menu or popover closes with `Press({.key = "Escape"})`. There is no click beside it, as a click needs a widget that the
mouse reaches.

## Time and work

- **The clock stands still.** `test.Advance(5s)` lets five seconds pass at once, with the timers and animations on the
  way.
- **Every action settles**: the tasks and jobs that follow from it are done when it returns. After the test itself
  changed a signal, call `test.Settle()`.
- **Jobs of `App::Spawn` run on the thread of the test**, in order, so give the app something fast to work with instead
  of a server.
- **Other threads** of the app come back by `App::Post`: wait for them with `test.WaitUntil`.

## The system around the app

The test has its own clipboard and preferences, collects the links that are opened, and answers file dialogs:

```cpp
window.Click({.name = "Attach"});
test.AnswerFileDialog(std::vector<std::string>{"/tmp/a.pdf"});
CHECK(window.Has({.name = "a.pdf"}));
```

An app that sets `WindowOptions::fullscreen` gets a screen of 1920 x 1080. `SetFullscreen` does what a key binding of the
desktop does, or a desktop that refuses:

```cpp
window.Press({.key = "F11"});
CHECK(window.fullscreen());
window.SetFullscreen(false);
CHECK(window.Has({.name = "All videos"}));
```

`maximized` and `SetMaximized` do the same for `WindowOptions::maximized`.

## Limits

- Nothing is drawn, so a test cannot check how something looks.
- Texts have the fonts of the computer. Do not count on exact sizes, or set `FONTCONFIG_FILE` to a configuration with
  fonts of your own.
