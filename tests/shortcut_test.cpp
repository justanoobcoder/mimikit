// The shortcuts of a window.

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "core/input.hpp"
#include "mimikit/app.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// A text field that "/" focuses, with Ctrl+K as another shortcut and a button after it.
struct Fixture {
  Fixture()
      : window(Column({}, TextField({.value = value, .focus = focus}), Button({.label = "ok"}),
                      Dialog({.open = dialog}, [] { return Button({.label = "close"}); }))) {
    window.root.set_shortcuts({{.keys = {.key = "/"},
                                .on_press =
                                  [this] {
                                    ++slashes;
                                    focus.Focus();
                                  }},
                               {.keys = {.control = true, .key = "k"},
                                .on_press = [this] { seen.push_back(value.Peek()); }},
                               {.keys = {.control = true, .key = "k"},
                                .on_press = [this] { seen.emplace_back("second"); }}});
    window.root.OnFocusChange(true);
    window.Paint();
  }

  void Slash(bool repeated = false) {
    window.root.OnKey({.text = "/", .symbol = "/", .repeated = repeated});
  }
  void ControlK() { window.root.OnKey({.modifiers = {.control = true}, .symbol = "k"}); }

  Signal<std::string> value{std::string()};
  FocusHandle focus;
  Signal<bool> dialog{false};
  int slashes = 0;
  std::vector<std::string> seen;
  TestWindow window;
};

TEST_CASE("a shortcut runs without a focus, and from a widget that does not use its key") {
  Fixture f;
  f.ControlK();
  CHECK(f.seen.size() == 1);
  Down(f.window, Key::kTab);
  Down(f.window, Key::kTab);  // On the button.
  f.ControlK();
  CHECK(f.seen == std::vector<std::string>{"", ""});
  f.window.root.OnKey({.modifiers = {.shift = true, .control = true}, .symbol = "k"});
  f.window.root.OnKey({.modifiers = {.control = true}, .symbol = "k", .repeated = true});
  f.window.root.OnKey({.modifiers = {.control = true}, .pressed = false});
  CHECK(f.seen.size() == 2);
}

TEST_CASE("a held shortcut that focuses a field does not type its key there") {
  Fixture f;
  f.Slash();
  CHECK(f.slashes == 1);
  CHECK(f.window.host.text_input != nullptr);
  f.Slash(true);
  f.window.root.OnKey({.modifiers = {.shift = true}});  // Shift alone.
  f.Slash(true);
  CHECK(f.value.Peek().empty());
  CHECK(f.slashes == 1);
  // From the next press on it is a letter of the field, also held.
  f.window.root.OnKey({.pressed = false});
  f.Slash();
  f.Slash(true);
  CHECK(f.value.Peek() == "//");
  CHECK(f.slashes == 1);
}

TEST_CASE("a shortcut sees the text that is being composed") {
  Fixture f;
  f.Slash();
  f.window.root.OnTextInput({.preedit = "việ", .preedit_cursor = TextRange{.begin = 5, .end = 5}});
  f.ControlK();
  CHECK(f.seen == std::vector<std::string>{"việ"});
}

TEST_CASE("a repeated shortcut sees the text that is being composed") {
  const Signal<std::string> value{std::string()};
  std::vector<std::string> seen;
  TestWindow window(
    Shortcuts({.shortcuts = {{.keys = {.control = true, .key = "k"},
                              .on_press = [&seen, value] { seen.push_back(value.Peek()); },
                              .repeats = true}}},
              TextField({.value = value})));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  window.root.OnKey({.modifiers = {.control = true}, .symbol = "k"});
  window.root.OnTextInput({.preedit = "vi\u1ec7"});
  window.root.OnKey({.modifiers = {.control = true}, .symbol = "k", .repeated = true});
  CHECK(seen == std::vector<std::string>{"", "vi\u1ec7"});
}

TEST_CASE("the shortcuts of a window rest while a dialog is open") {
  Fixture f;
  f.dialog.set(true);
  f.window.Paint();
  f.ControlK();
  f.Slash();
  CHECK(f.seen.empty());
  CHECK(f.slashes == 0);
  f.dialog.set(false);
  f.window.Paint();
  f.ControlK();
  CHECK(f.seen.size() == 1);
}

TEST_CASE("undo brings back what a shortcut cleared, also in the middle of a composition") {
  const Signal<std::string> value{std::string()};
  TestWindow window(TextField({.value = value}));
  window.root.set_shortcuts(
    {{.keys = {.control = true, .key = "k"}, .on_press = [value] { value.set(""); }}});
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  SUBCASE("composed") {
    window.root.OnTextInput({.preedit = "việt", .preedit_cursor = TextRange{.begin = 6, .end = 6}});
  }
  SUBCASE("typed since the last frame") { window.root.OnKey({.text = "việt"}); }
  window.root.OnKey({.modifiers = {.control = true}, .symbol = "k"});
  CHECK(value.Peek().empty());
  Down(window, Key::kZ, {.control = true});
  CHECK(value.Peek() == "việt");
}

TEST_CASE("a character that needs Shift in a layout is found without naming Shift") {
  std::vector<std::string> seen;
  TestWindow window(Text("a"));
  const auto shortcut = [&seen](Shortcut keys, std::string name) {
    return WindowShortcut{.keys = std::move(keys),
                          .on_press = [&seen, name = std::move(name)] { seen.push_back(name); }};
  };
  window.root.set_shortcuts({shortcut({.key = "/"}, "slash"),
                             shortcut({.shift = true, .key = "?"}, "help"),
                             shortcut({.control = true, .key = "k"}, "k"),
                             shortcut({.control = true, .shift = true, .key = "k"}, "K")});
  window.root.OnKey({.modifiers = {.shift = true}, .symbol = "/"});  // German: Shift+7.
  window.root.OnKey({.symbol = "?"});
  window.root.OnKey({.modifiers = {.control = true}, .symbol = "k"});
  window.root.OnKey({.modifiers = {.shift = true, .control = true}, .symbol = "k"});
  CHECK(seen == std::vector<std::string>{"slash", "help", "k", "K"});
}

TEST_CASE("a character that no row starts with is a shortcut in a focused list") {
  int slashes = 0;
  const Signal<std::optional<int>> selected{std::nullopt};
  TestWindow window(ListView(
    std::vector<int>{1, 2}, [](int item) { return item; },
    [](const Signal<int>&) { return Text("row"); },
    {.selected = selected, .text = [](int item) { return item == 1 ? "one" : "t/o"; }}));
  window.root.set_shortcuts({{.keys = {.key = "/"}, .on_press = [&slashes] { ++slashes; }}});
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  window.root.OnKey({.text = "/", .symbol = "/"});
  window.root.OnKey({.text = "/", .symbol = "/"});
  CHECK(slashes == 2);
  // In the middle of a word it belongs to that.
  window.root.OnKey({.text = "t", .symbol = "t"});
  window.root.OnKey({.text = "/", .symbol = "/"});
  CHECK(slashes == 2);
  CHECK(selected.Peek() == 2);
}

void Enter(TestWindow& window, KeyModifiers modifiers = {}, bool repeated = false) {
  window.root.OnKey({.key = Key::kEnter, .modifiers = modifiers, .repeated = repeated});
}

void ReleaseEnter(TestWindow& window) { window.root.OnKey({.key = Key::kEnter, .pressed = false}); }

constexpr KeyModifiers kControl{.control = true};
constexpr KeyModifiers kControlShift{.shift = true, .control = true};

TEST_CASE("Enter is a key of a shortcut, and Shift counts for it") {
  std::vector<std::string> seen;
  TestWindow window(Text("a"));
  const auto shortcut = [&seen](Shortcut keys, std::string name) {
    return WindowShortcut{.keys = std::move(keys),
                          .on_press = [&seen, name = std::move(name)] { seen.push_back(name); }};
  };
  window.root.set_shortcuts({shortcut({.key = "Enter"}, "plain"),
                             shortcut({.control = true, .key = "Enter"}, "send"),
                             shortcut({.control = true, .shift = true, .key = "Enter"}, "all")});
  Enter(window);
  Enter(window, kControl);
  Enter(window, kControlShift);
  Enter(window, {.shift = true});
  Enter(window, kControl, true);
  ReleaseEnter(window);
  CHECK(seen == std::vector<std::string>{"plain", "send", "all"});
}

TEST_CASE("a key that types nothing is one of a shortcut, unless a widget uses it") {
  int deletes = 0;
  TestWindow window(TextField({}));
  window.root.set_shortcuts({{.keys = {.key = "Delete"}, .on_press = [&deletes] { ++deletes; }}});
  window.Paint();
  window.root.OnKey({.key = Key::kDelete});
  CHECK(deletes == 1);
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  Down(window, Key::kDelete);
  CHECK(deletes == 1);
}

TEST_CASE("Ctrl+Enter reaches the shortcuts from fields, areas and buttons") {
  const Signal<std::string> value{std::string()};
  const Signal<bool> open{false};
  int submits = 0;
  int clicks = 0;
  int sent = 0;
  int window_sent = 0;
  Element (*make)(const Signal<std::string>&, int&, int&) = nullptr;
  SUBCASE("a TextField") {
    make = [](const Signal<std::string>& text, int&, int&) { return TextField({.value = text}); };
  }
  SUBCASE("a TextField that submits") {
    make = [](const Signal<std::string>& text, int& submitted, int&) {
      return TextField({.value = text, .on_submit = [&submitted] { ++submitted; }});
    };
  }
  SUBCASE("a TextArea") {
    make = [](const Signal<std::string>& text, int&, int&) { return TextArea({.value = text}); };
  }
  SUBCASE("a Button") {
    make = [](const Signal<std::string>&, int&, int& clicked) {
      return Button({.label = "ok", .on_click = [&clicked] { ++clicked; }});
    };
  }
  TestWindow window(Column({}, Dialog({.open = open,
                                       .shortcuts = {{.keys = {.control = true, .key = "Enter"},
                                                      .on_press = [&sent] { ++sent; }}}},
                                      [&] { return make(value, submits, clicks); })));
  window.root.set_shortcuts(
    {{.keys = {.control = true, .key = "Enter"}, .on_press = [&window_sent] { ++window_sent; }}});
  window.root.OnFocusChange(true);
  open.set(true);
  window.Paint();
  Enter(window, kControl);
  ReleaseEnter(window);
  CHECK(sent == 1);
  CHECK(window_sent == 0);
  CHECK(submits == 0);
  CHECK(clicks == 0);
  CHECK(value.Peek().empty());
}

TEST_CASE("the shortcuts of a dialog work without a focus, and only while it is on top") {
  const Signal<bool> first{false};
  const Signal<bool> second{false};
  std::vector<std::string> seen;
  const auto shortcuts = [&seen](const std::string& name) {
    return std::vector<WindowShortcut>{
      {.keys = {.control = true, .key = "k"}, .on_press = [&seen, name] { seen.push_back(name); }}};
  };
  TestWindow window(
    Column({}, Dialog({.open = first, .shortcuts = shortcuts("first")}, [] { return Text("a"); }),
           Dialog({.open = second, .shortcuts = shortcuts("second")}, [] { return Text("b"); })));
  window.root.set_shortcuts(shortcuts("window"));
  window.root.OnFocusChange(true);
  window.Paint();
  const auto control_k = [&window] { window.root.OnKey({.modifiers = kControl, .symbol = "k"}); };
  control_k();
  first.set(true);
  control_k();  // Also before its first frame.
  window.Paint();
  control_k();
  second.set(true);
  window.Paint();
  control_k();
  second.set(false);
  control_k();
  first.set(false);
  control_k();
  CHECK(seen == std::vector<std::string>{"window", "first", "first", "second", "first", "window"});
}

TEST_CASE("a shortcut of a dialog sees the text that is being composed") {
  const Signal<std::string> value{std::string()};
  const Signal<bool> open{true};
  std::string seen;
  TestWindow window(Dialog({.open = open,
                            .shortcuts = {{.keys = {.control = true, .key = "Enter"},
                                           .on_press = [&] { seen = value.Peek(); }}}},
                           [value] { return TextArea({.value = value}); }));
  window.root.OnFocusChange(true);
  window.Paint();
  window.root.OnTextInput({.preedit = "việ", .preedit_cursor = TextRange{.begin = 5, .end = 5}});
  Enter(window, kControl);
  CHECK(seen == "việ");
}

TEST_CASE("a shortcut may close its dialog, and its held key does nothing below") {
  const Signal<bool> open{false};
  int clicks = 0;
  int sent = 0;
  TestWindow window(Column(
    {}, Button({.label = "write", .on_click = [&clicks] { ++clicks; }}),
    Dialog({.open = open,
            .shortcuts = {{.keys = {.control = true, .key = "Enter"},
                           .on_press =
                             [open, &sent, kept = std::make_shared<int>(1)] {
                               open.set(false);
                               sent += *kept;  // The dialog holds this until the key is done.
                             }}}},
           [] { return TextArea({.value = Signal<std::string>(std::string())}); })));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  open.set(true);
  window.Paint();
  Enter(window, kControl);
  CHECK(sent == 1);
  window.Paint();
  Enter(window, kControl, true);
  window.root.OnKey({});  // Control is let go first.
  Enter(window, {}, true);
  ReleaseEnter(window);
  CHECK(clicks == 0);
  // The Button has the focus again.
  Enter(window);
  CHECK(clicks == 1);
}

TEST_CASE("a ShortcutField shows Enter, and records it with a modifier") {
  const Signal<std::optional<Shortcut>> value{Shortcut{.control = true, .key = "Enter"}};
  TestWindow window(ShortcutField({.value = value}));
  window.root.OnFocusChange(true);
  // The glyphs of its label.
  const auto glyphs = [](TestWindow& shown) {
    std::vector<uint32_t> ids;
    for (const GlyphRun& run : Runs(shown.Paint())) {
      for (const auto& glyph : run.glyphs) {
        ids.push_back(glyph.id);
      }
    }
    return ids;
  };
  TestWindow label(Text("Ctrl + Enter", {.weight = 600}));
  CHECK(glyphs(window) == glyphs(label));
  value.set(std::nullopt);
  Down(window, Key::kTab);
  Enter(window);  // Starts recording.
  Enter(window, kControl);
  CHECK(value.Peek() == Shortcut{.control = true, .key = "Enter"});
}

// Records its name when a key is pressed.
WindowShortcut Noted(Log& log, const std::string& name, Shortcut keys, Prop<bool> disabled = false,
                     bool repeats = false) {
  return {.keys = std::move(keys),
          .on_press = [&log, name] { log.push_back(name); },
          .disabled = std::move(disabled),
          .repeats = repeats};
}

void Letter(TestWindow& window, const std::string& letter, bool repeated = false) {
  window.root.OnKey({.text = letter, .symbol = letter, .repeated = repeated});
}

TEST_CASE("shortcuts around the focus come from the inside outwards, after the focused widget") {
  Log log;
  const Signal<std::string> value{std::string()};
  Element inner = Shortcuts({.shortcuts = {Noted(log, "inner a", {.key = "a"})}},
                            Column({}, Button({.label = "one"}), TextField({.value = value})));
  TestWindow window(Column({},
                           Shortcuts({.shortcuts = {Noted(log, "outer a", {.key = "a"}),
                                                    Noted(log, "outer b", {.key = "b"})}},
                                     std::move(inner)),
                           Button({.label = "beside"})));
  window.root.set_shortcuts(
    {Noted(log, "window a", {.key = "a"}), Noted(log, "window c", {.key = "c"})});
  window.root.OnFocusChange(true);
  window.Paint();
  const auto type = [&window] {
    for (const char* letter : {"a", "b", "c"}) {
      Letter(window, letter);
    }
  };
  type();  // Without a focus.
  CHECK(std::exchange(log, {}) == Log{"window a", "window c"});
  Down(window, Key::kTab);
  type();
  CHECK(std::exchange(log, {}) == Log{"inner a", "outer b", "window c"});
  Down(window, Key::kTab);
  type();
  CHECK(std::exchange(log, {}).empty());
  CHECK(value.Peek() == "abc");
  Down(window, Key::kTab);
  type();
  CHECK(log == Log{"window a", "window c"});
}

TEST_CASE("a part of a window can keep the keys that it does not use") {
  Log log;
  TestWindow window(
    Shortcuts({.shortcuts = {Noted(log, "own", {.key = "a"})}, .keep_plain_keys = true},
              Column({}, Button({.label = "one"}), Button({.label = "two"}))));
  window.root.set_shortcuts({Noted(log, "window b", {.key = "b"}),
                             Noted(log, "window B", {.shift = true, .key = "b"}),
                             Noted(log, "window ctrl b", {.control = true, .key = "b"})});
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  Down(window, Key::kTab);  // Not kept.
  Letter(window, "a");
  Letter(window, "b");
  window.root.OnKey({.modifiers = {.shift = true}, .text = "B", .symbol = "b"});
  window.root.OnKey({.modifiers = kControl, .symbol = "b"});
  CHECK(log == Log{"own", "window ctrl b"});
}

TEST_CASE("a disabled shortcut leaves the key to what comes after it") {
  Log log;
  const Signal<bool> disabled{true};
  TestWindow window(Shortcuts({.shortcuts = {Noted(log, "first", {.key = "a"}, disabled),
                                             Noted(log, "second", {.key = "a"})}},
                              Button({.label = "one"})));
  window.root.set_shortcuts({Noted(log, "window b", {.key = "b"}, disabled)});
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  Letter(window, "a");
  Letter(window, "b");
  disabled.set(false);
  Letter(window, "a");
  Letter(window, "b");
  CHECK(log == Log{"second", "first", "window b"});
}

TEST_CASE("a held key repeats a shortcut that says so, as long as it can be reached") {
  Log log;
  const Signal<bool> disabled{false};
  const Signal<bool> open{false};
  const Signal<bool> shown{true};
  TestWindow window(
    Column({},
           If(shown,
              [&log] {
                return Shortcuts({.shortcuts = {Noted(log, "part", {.key = "k"}, false, true)}},
                                 Button({.label = "one"}));
              }),
           Dialog({.open = open, .shortcuts = {Noted(log, "dialog", {.key = "j"}, false, true)}},
                  [] { return Text("a"); })));
  window.root.set_shortcuts({Noted(log, "j", {.key = "j"}, disabled, true),
                             Noted(log, "k", {.key = "k"}, false, true),
                             Noted(log, "once", {.key = "o"})});
  window.root.OnFocusChange(true);
  window.Paint();
  Letter(window, "j", true);  // Pressed before the window had the focus.
  CHECK(log.empty());
  SUBCASE("of the window") {
    Letter(window, "j");
    Letter(window, "j", true);
    Letter(window, "o");
    Letter(window, "o", true);
    CHECK(log == Log{"j", "j", "once"});
  }
  SUBCASE("disabled meanwhile") {
    Letter(window, "j");
    disabled.set(true);
    Letter(window, "j", true);
    CHECK(log == Log{"j"});
  }
  SUBCASE("behind a dialog that opened meanwhile, which has the same key") {
    Letter(window, "j");
    open.set(true);
    window.Paint();
    Letter(window, "j", true);
    CHECK(log == Log{"j"});
    Letter(window, "j");
    Letter(window, "j", true);
    CHECK(log == Log{"j", "dialog", "dialog"});
  }
  SUBCASE("while the modifier of another one is let go") {
    window.root.set_shortcuts({Noted(log, "ctrl j", {.control = true, .key = "j"}),
                               Noted(log, "j", {.key = "j"}, false, true)});
    window.root.OnKey({.modifiers = kControl, .symbol = "j"});
    Letter(window, "j", true);
    CHECK(log == Log{"ctrl j"});
  }
  SUBCASE("disabled meanwhile, before another one with the same key") {
    window.root.set_shortcuts({Noted(log, "first", {.key = "j"}, disabled, true),
                               Noted(log, "second", {.key = "j"}, false, true)});
    Letter(window, "j");
    disabled.set(true);
    Letter(window, "j", true);
    CHECK(log == Log{"first"});
    window.root.set_shortcuts({});
    Letter(window, "j", true);
    CHECK(log == Log{"first"});
  }
  SUBCASE("of a part that goes away") {
    Down(window, Key::kTab);
    Letter(window, "k");
    Letter(window, "k", true);
    shown.set(false);
    window.Paint();
    Letter(window, "k", true);
    CHECK(log == Log{"part", "part"});
  }
  SUBCASE("with a modifier that is let go first") {
    window.root.set_shortcuts({Noted(log, "ctrl j", {.control = true, .key = "j"}, false, true),
                               Noted(log, "j", {.key = "j"}, false, true)});
    window.root.OnKey({.modifiers = kControl, .symbol = "j"});
    Letter(window, "j");
    CHECK(log == Log{"ctrl j", "j"});
  }
}

TEST_CASE("a shortcut for Escape comes before the dialog") {
  Log log;
  const Signal<bool> open{true};
  const Signal<bool> disabled{false};
  std::vector<WindowShortcut> of_dialog;
  std::vector<WindowShortcut> of_part;
  std::vector<WindowShortcut>* which = &of_dialog;
  SUBCASE("of the dialog") {}
  SUBCASE("of a part of it") { which = &of_part; }
  which->push_back(Noted(log, "escape", {.key = "Escape"}, disabled));
  TestWindow window(Dialog({.open = open, .shortcuts = of_dialog}, [of_part] {
    return Shortcuts({.shortcuts = of_part}, Button({.label = "a"}));
  }));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kEscape);
  window.root.OnKey({.key = Key::kEscape, .repeated = true});
  CHECK(log == Log{"escape"});
  CHECK(open.Peek());
  disabled.set(true);
  Down(window, Key::kEscape);
  CHECK(log.size() == 1);
  CHECK_FALSE(open.Peek());
}

TEST_CASE("Escape is a key of a shortcut of the window") {
  Log log;
  TestWindow window(Text("a"));
  window.root.set_shortcuts({Noted(log, "escape", {.key = "Escape"})});
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kEscape);
  CHECK(log == Log{"escape"});
}

TEST_CASE("a part of a dialog that keeps its keys keeps Escape too") {
  const Signal<bool> open{true};
  TestWindow window(Dialog(
    {.open = open}, [] { return Shortcuts({.keep_plain_keys = true}, Button({.label = "a"})); }));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kEscape);
  CHECK(open.Peek());
}

}  // namespace
}  // namespace mimikit
