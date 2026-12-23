// The shortcuts of a window.

#include <functional>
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

}  // namespace
}  // namespace mimikit
