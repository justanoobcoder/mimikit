#include "mimikit/shortcut.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

constexpr KeyModifiers kControl{.control = true};

// A field with Ctrl+K and a button after it, in a window with the focus.
struct Fixture {
  Fixture()
      : window(Column({}, ShortcutField({.value = value, .prompt = "keys", .disabled = disabled}),
                      Button({.label = "next"}))) {
    window.root.OnFocusChange(true);
    window.Paint();
  }

  void Click() {
    Press(window, 5, 5);
    Release(window, 5, 5);
  }
  void Type(const std::string& symbol, KeyModifiers modifiers = {}, Key key = Key::kUnknown) {
    window.root.OnKey({.key = key, .modifiers = modifiers, .symbol = symbol});
    window.root.OnKey({.key = key, .modifiers = modifiers, .pressed = false});
  }
  // By the ring in the accent color, which a pointer alone does not give.
  bool Recording() {
    return std::get<RoundedRect>(window.Paint().items.at(0)).border_width == style::kRingWidth;
  }

  Signal<std::optional<Shortcut>> value{Shortcut{.control = true, .key = "k"}};
  Signal<bool> disabled{false};
  TestWindow window;
};

TEST_CASE("a shortcut is recorded after a click, with the modifiers held") {
  Fixture f;
  f.Type("a", kControl);
  CHECK(f.value.Peek() == Shortcut{.control = true, .key = "k"});

  f.Click();
  CHECK(f.Recording());
  f.Type("", kControl);  // Control alone.
  f.Type("a");           // Would keep the letter from being typed anywhere.
  f.Type("A", {.shift = true});
  CHECK(f.Recording());
  CHECK(f.value.Peek() == Shortcut{.control = true, .key = "k"});
  f.Type("=", {.control = true, .alt = true});
  CHECK(f.value.Peek() == Shortcut{.control = true, .alt = true, .key = "="});
  CHECK_FALSE(f.Recording());
  f.Type("b", kControl);
  CHECK(f.value.Peek()->key == "=");
}

TEST_CASE("a shortcut that the app refuses is not taken, and the field waits on") {
  const Signal<std::optional<Shortcut>> value{std::nullopt};
  std::vector<Shortcut> asked;
  TestWindow window(ShortcutField({.value = value, .accept = [&asked](const Shortcut& shortcut) {
                                     asked.push_back(shortcut);
                                     return shortcut.key != "a";
                                   }}));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  Down(window, Key::kEnter);
  const auto type = [&window](const char* symbol) {
    window.root.OnKey({.modifiers = kControl, .symbol = symbol});
  };
  type("a");
  CHECK_FALSE(value.Peek());
  type("b");
  CHECK(value.Peek() == Shortcut{.control = true, .key = "b"});
  type("c");
  CHECK(asked.size() == 2);
}

TEST_CASE("a held shortcut is offered to the app once") {
  const Signal<std::optional<Shortcut>> value{std::nullopt};
  int asked = 0;
  TestWindow window(
    ShortcutField({.value = value, .accept = [&asked](const Shortcut& /*shortcut*/) {
                     ++asked;
                     return false;
                   }}));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  Down(window, Key::kEnter);
  KeyEvent key{.modifiers = kControl, .symbol = "a"};
  window.root.OnKey(key);
  key.repeated = true;
  window.root.OnKey(key);
  window.root.OnKey(key);
  CHECK(asked == 1);
}

TEST_CASE("the app is told of each press that lacks a modifier, and the field waits on") {
  const Signal<std::optional<Shortcut>> value{std::nullopt};
  int missing = 0;
  TestWindow window(
    ShortcutField({.value = value, .on_missing_modifier = [&missing] { ++missing; }}));
  window.root.OnFocusChange(true);
  window.Paint();
  window.root.OnKey({.symbol = "k"});
  CHECK(missing == 0);  // Not recording.

  Press(window, 5, 5);
  Release(window, 5, 5);
  window.root.OnKey({.symbol = "k"});
  window.root.OnKey({.symbol = "k", .repeated = true});
  window.root.OnKey({.pressed = false});
  CHECK(missing == 1);
  window.root.OnKey({.modifiers = {.shift = true}, .symbol = "k"});
  window.root.OnKey({.key = Key::kDelete});
  CHECK(missing == 3);
  window.root.OnKey({});                       // A modifier alone.
  window.root.OnKey({.modifiers = kControl});  // One that cannot be recorded.
  CHECK(missing == 3);
  window.root.OnKey({.modifiers = kControl, .symbol = "k"});
  CHECK(value.Peek() == Shortcut{.control = true, .key = "k"});
  CHECK(missing == 3);
}

TEST_CASE("a function key needs no modifier") {
  Fixture f;
  f.Click();
  f.Type("F5");
  CHECK(f.value.Peek() == Shortcut{.key = "F5"});
}

TEST_CASE("a key that types nothing is recorded by its name, with a modifier") {
  Fixture f;
  f.Click();
  f.Type("", {}, Key::kDelete);
  CHECK(f.Recording());
  f.Type("", {.shift = true, .control = true}, Key::kPageUp);
  CHECK(f.value.Peek() == Shortcut{.control = true, .shift = true, .key = "PageUp"});
  CHECK(ShortcutLabel(*f.value.Peek()) == "Ctrl + Shift + Page Up");
}

TEST_CASE("the keys that start a recording do not end it, and those recorded start none") {
  Fixture f;
  Down(f.window, Key::kTab);
  SUBCASE("Space") { f.Type(" ", {}, Key::kSpace); }
  SUBCASE("Enter") { f.Type("", {}, Key::kEnter); }
  f.Type(" ", {.super = true}, Key::kSpace);
  CHECK(f.value.Peek() == Shortcut{.super = true, .key = " "});
  f.Type("c", kControl);
  CHECK(f.value.Peek()->key == " ");
}

TEST_CASE("a recording is given up without a change") {
  Fixture f;
  f.Click();
  SUBCASE("by Escape") { f.Type("", {}, Key::kEscape); }
  SUBCASE("by Tab") { Down(f.window, Key::kTab); }
  SUBCASE("by a click elsewhere") {
    Press(f.window, 5, 95);
    Release(f.window, 5, 95);
  }
  SUBCASE("by the window losing the focus") {
    f.window.root.OnFocusChange(false);
    f.window.root.OnFocusChange(true);
  }
  SUBCASE("by being disabled") {
    f.disabled.set(true);
    f.disabled.set(false);
  }
  CHECK_FALSE(f.Recording());
  f.Type("a", kControl);
  CHECK(f.value.Peek() == Shortcut{.control = true, .key = "k"});
}

TEST_CASE("a click that ends after Tab moved the focus records nothing") {
  Fixture f;
  Press(f.window, 5, 5);
  Down(f.window, Key::kTab);
  Release(f.window, 5, 5);
  CHECK_FALSE(f.Recording());
}

TEST_CASE("Tab ends the recording of a field that is alone in its window") {
  const Signal<std::optional<Shortcut>> value{std::nullopt};
  TestWindow window(ShortcutField({.value = value}));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 5, 5);
  Release(window, 5, 5);
  Down(window, Key::kTab);
  window.root.OnKey({.modifiers = kControl, .symbol = "a"});
  CHECK(value.Peek() == std::nullopt);
}

TEST_CASE("the end of a recording repaints, also if the text stays the same") {
  TestWindow window(ShortcutField({.prompt = "none", .placeholder = "none"}));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 5, 5);
  Release(window, 5, 5);
  window.Paint();
  const int before = window.host.invalidations;
  Down(window, Key::kEscape);
  CHECK(window.host.invalidations == before + 1);
}

TEST_CASE("Shift+F10 is recorded, and opens the menu around the field otherwise") {
  const Signal<std::optional<Shortcut>> value{std::nullopt};
  TestWindow window(ContextMenu(ShortcutField({.value = value}),
                                [] { return std::vector<MenuItem>{{.label = "a"}}; }));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 5, 5);
  Release(window, 5, 5);
  const KeyEvent menu{.key = Key::kF10, .modifiers = {.shift = true}, .symbol = "F10"};
  window.root.OnKey(menu);
  CHECK(window.host.popups.empty());
  CHECK(value.Peek() == Shortcut{.shift = true, .key = "F10"});
  // Still held down.
  KeyEvent repeat = menu;
  repeat.repeated = true;
  window.root.OnKey(repeat);
  CHECK(window.host.popups.empty());
  window.root.OnKey(menu);
  CHECK(window.host.popups.size() == 1);
}

TEST_CASE("Escape gives up the recording before it closes a dialog") {
  const Signal<bool> open{true};
  TestWindow window(Column({}, Dialog({.open = open}, [] { return ShortcutField({}); })));
  window.root.OnFocusChange(true);
  window.Paint(400, 200);
  Down(window, Key::kEnter);
  Down(window, Key::kEscape);
  CHECK(open.Peek());
  Down(window, Key::kEscape);
  CHECK_FALSE(open.Peek());
}

TEST_CASE("the text names the shortcut, the prompt or the placeholder") {
  const Signal<std::optional<Shortcut>> value{std::nullopt};
  TestWindow window(ShortcutField({.value = value, .prompt = "p", .placeholder = "none"}));
  // Counted, as the glyphs do not say their letters.
  const auto glyphs = [&window] {
    size_t count = 0;
    for (const GlyphRun& run : Runs(window.Paint(300, 40))) {
      count += run.glyphs.size();
    }
    return count;
  };
  CHECK(glyphs() == 4);
  value.set(Shortcut{.control = true, .alt = true, .shift = true, .super = true, .key = " "});
  CHECK(glyphs() == std::string("Ctrl+Alt+Shift+Super+Space").size() + 8);
  value.set(Shortcut{.key = "F12"});
  CHECK(glyphs() == 3);
  Press(window, 5, 5);
  Release(window, 5, 5);
  CHECK(glyphs() == 1);
}

}  // namespace
}  // namespace mimikit
