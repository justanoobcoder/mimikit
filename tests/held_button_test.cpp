#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/widget.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// A button that is held, among what can end that. The button is at the top left, the menu below it.
struct Fixture {
  Fixture() {
    window.emplace(Column(
      {.align = Align::kStart},
      If(shown,
         [this] {
           return Column({}, Show(seen, Button({.label = "Hold",
                                                .on_click = [this] { ++clicks; },
                                                .disabled = disabled,
                                                .pressed = pressed})));
         }),
      MenuButton({.label = "Menu", .items = [] { return std::vector<MenuItem>{{.label = "x"}}; }}),
      Dialog({.open = dialog, .accessible_name = "Dialog"}, [] { return Text("text"); })));
    window->root.OnFocusChange(true);
    Settle();
  }

  // As the app does after each event.
  void Settle() {
    if (window) {
      window->Paint();
      window->host.RunTasks();
    }
  }
  void PressDown() {
    Press(*window, 5, 5);
    Settle();
  }
  void SpaceDown() {
    Down(*window, Key::kTab);
    Down(*window, Key::kSpace);
    Settle();
  }

  Signal<bool> shown{true};
  Signal<bool> seen{true};
  Signal<bool> disabled{false};
  Signal<bool> dialog{false};
  Signal<bool> pressed{false};
  int clicks = 0;
  Log told;  // Each change of `pressed`.
  std::optional<TestWindow> window;
  Effect follow{[this] { told.emplace_back(pressed.get() ? "down" : "up"); }};
};

TEST_CASE("a button tells for how long the pointer holds it") {
  Fixture f;
  Send(*f.window, PointerAction::kMove, 5, 5);
  f.Settle();
  CHECK(f.told == Log{"up"});
  f.PressDown();
  CHECK(f.told == Log{"up", "down"});
  CHECK(f.clicks == 0);
  Send(*f.window, PointerAction::kMove, 7, 6);
  f.Settle();
  CHECK(f.told == Log{"up", "down"});
  Release(*f.window, 7, 6);
  CHECK(f.clicks == 1);
  f.Settle();
  CHECK(f.told == Log{"up", "down", "up"});
}

TEST_CASE("a button is not held while the pointer is dragged off it") {
  Fixture f;
  f.PressDown();
  Send(*f.window, PointerAction::kMove, 190, 90);
  f.Settle();
  CHECK_FALSE(f.pressed.Peek());
  Send(*f.window, PointerAction::kMove, 5, 5);
  f.Settle();
  CHECK(f.pressed.Peek());
  Send(*f.window, PointerAction::kMove, 190, 90);
  Release(*f.window, 190, 90);
  f.Settle();
  CHECK_FALSE(f.pressed.Peek());
  CHECK(f.clicks == 0);
}

TEST_CASE("Space holds a button, and Enter only clicks it") {
  Fixture f;
  f.SpaceDown();
  CHECK(f.pressed.Peek());
  f.window->root.OnKey({.key = Key::kSpace, .repeated = true});
  f.Settle();
  CHECK(f.told == Log{"up", "down"});
  f.window->root.OnKey({.key = Key::kSpace, .pressed = false});
  CHECK(f.clicks == 1);
  f.Settle();
  CHECK(f.told == Log{"up", "down", "up"});
  Down(*f.window, Key::kEnter);
  f.Settle();
  CHECK(f.clicks == 2);
  CHECK(f.told == Log{"up", "down", "up"});
}

TEST_CASE("only the primary button holds, and not a disabled one") {
  Fixture f;
  Send(*f.window, PointerAction::kPress, 5, 5, PointerButton::kSecondary);
  f.Settle();
  f.disabled.set(true);
  f.PressDown();
  CHECK(f.told == Log{"up"});
}

TEST_CASE("whatever ends a press ends the hold") {
  const std::pair<const char*, std::function<void(Fixture&)>> ends[] = {
    {"disabled", [](Fixture& f) { f.disabled.set(true); }},
    {"removed", [](Fixture& f) { f.shown.set(false); }},
    {"hidden", [](Fixture& f) { f.seen.set(false); }},
    {"the window loses the focus", [](Fixture& f) { f.window->root.OnFocusChange(false); }},
    {"a dialog opens", [](Fixture& f) { f.dialog.set(true); }},
    {"a menu opens",
     [](Fixture& f) {
       const auto tree = f.window->root.GetAccessibleTree();
       for (const AccessibleNode& node : tree.nodes) {
         if (node.name == "Menu") {
           f.window->root.Perform(node.id, {.kind = AccessibleAction::Kind::kClick});
         }
       }
       CHECK(f.window->host.popups.size() == 1);
     }},
    {"the window closes", [](Fixture& f) { f.window.reset(); }},
  };
  for (const auto& [name, end] : ends) {
    CAPTURE(name);
    for (const bool space : {false, true}) {
      CAPTURE(space);
      Fixture f;
      if (space) {
        f.SpaceDown();
      } else {
        f.PressDown();
      }
      REQUIRE(f.pressed.Peek());
      end(f);
      f.Settle();
      CHECK_FALSE(f.pressed.Peek());
      CHECK(f.told == Log{"up", "down", "up"});
      CHECK(f.clicks == 0);
    }
  }
}

TEST_CASE("the hold ends with what only one kind of press has") {
  Fixture f;
  SUBCASE("the pointer leaves the window") {
    f.PressDown();
    Send(*f.window, PointerAction::kLeave, 0, 0);
  }
  SUBCASE("the focus moves on") {
    f.SpaceDown();
    Down(*f.window, Key::kTab);
  }
  f.Settle();
  CHECK(f.told == Log{"up", "down", "up"});
}

TEST_CASE("a hold that the app has not heard of yet ends all the same") {
  Fixture f;
  Press(*f.window, 5, 5);
  SUBCASE("the window goes before its tasks") {
    std::vector<std::move_only_function<void()>> tasks = std::move(f.window->host.tasks);
    f.window.reset();
    for (std::move_only_function<void()>& task : tasks) {
      const Batch batch;
      task();
    }
  }
  SUBCASE("the tasks never run") { f.window.reset(); }
  CHECK_FALSE(f.pressed.Peek());
  CHECK(f.clicks == 0);
}

}  // namespace
}  // namespace mimikit
