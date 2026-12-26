#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// A clickable text in a column, which does not stretch it.
struct Fixture {
  Fixture()
      : window(Column({.align = Align::kStart},
                      Clickable({.on_click = [this] { ++clicks; }, .disabled = disabled},
                                Box({.width = 60, .height = 20}, Text("heading"))))) {
    window.root.OnFocusChange(true);
    window.Paint();
  }

  // The background, which is the first rectangle; without one, that of nothing.
  RoundedRect Back() {
    for (const FrameItem& item : window.Paint().items) {
      if (const auto* rect = std::get_if<RoundedRect>(&item)) {
        return *rect;
      }
    }
    return {};
  }

  int clicks = 0;
  Signal<bool> disabled{false};
  TestWindow window;
};

TEST_CASE("any content can be clicked, by the pointer, Enter and Space") {
  Fixture f;
  Press(f.window, 5, 5);
  Release(f.window, 5, 5);
  CHECK(f.clicks == 1);
  Press(f.window, 100, 5);  // Beside it.
  Release(f.window, 100, 5);
  CHECK(f.clicks == 1);
  Down(f.window, Key::kTab);
  Down(f.window, Key::kEnter);
  CHECK(f.clicks == 2);
  Down(f.window, Key::kSpace);
  f.window.root.OnKey({.key = Key::kSpace, .pressed = false});
  CHECK(f.clicks == 3);
}

TEST_CASE("clickable content has a background only for the pointer, a press or the focus ring") {
  Fixture f;
  CHECK(f.Back().fill.alpha == 0);
  Send(f.window, PointerAction::kMove, 5, 5);
  CHECK(f.Back().fill == kLightTheme.button_hovered);
  CHECK(f.Back().rect == Rect{0, 0, 60, 20});
  Press(f.window, 5, 5);
  CHECK(f.Back().fill == kLightTheme.button_pressed);
  Release(f.window, 100, 5);
  CHECK(f.Back().fill.alpha == 0);
  Down(f.window, Key::kTab);
  CHECK(f.Back().border_width == style::kRingWidth);
}

TEST_CASE("disabled content is grey and is not clicked") {
  Fixture f;
  f.disabled.set(true);
  Press(f.window, 5, 5);
  Release(f.window, 5, 5);
  CHECK(f.clicks == 0);
  CHECK(Runs(f.window.Paint()).at(0).color == kLightTheme.disabled_text);
}

TEST_CASE("a click tells which keys were held") {
  std::vector<Click> clicks;
  const auto note = [&clicks](const Click& click) { clicks.push_back(click); };
  Element (*make)(ClickHandler) = nullptr;
  SUBCASE("on a Clickable") {
    make = [](ClickHandler handler) {
      return Clickable({.on_click = std::move(handler)}, Text("heading"));
    };
  }
  SUBCASE("on a Button") {
    make = [](ClickHandler handler) {
      return Button({.label = "heading", .on_click = std::move(handler)});
    };
  }
  TestWindow window(make(note));
  window.root.OnFocusChange(true);
  window.Paint();
  const auto click = [&window](KeyModifiers held) {
    Press(window, 5, 5);
    window.root.OnPointer({.action = PointerAction::kRelease,
                           .position = {.x = 5, .y = 5},
                           .button = PointerButton::kPrimary,
                           .modifiers = held});
  };
  click({.shift = true});
  click({.control = true});
  click({});
  Down(window, Key::kEnter, {.shift = true});
  Down(window, Key::kEnter, {.control = true});  // No click.
  Down(window, Key::kSpace);
  window.root.OnKey({.key = Key::kSpace, .modifiers = {.shift = true}, .pressed = false});
  std::vector<std::pair<bool, bool>> held;
  held.reserve(clicks.size());
  for (const Click& each : clicks) {
    held.emplace_back(each.shift, each.control);
  }
  CHECK(held == std::vector<std::pair<bool, bool>>{
                  {true, false}, {false, true}, {false, false}, {true, false}, {true, false}});
}

void DoNothing() {}

TEST_CASE("Ctrl does not count for a click with Space") {
  std::optional<Click> got;
  TestWindow window(
    Clickable({.on_click = [&got](const Click& click) { got = click; }}, Text("a")));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  Down(window, Key::kSpace);
  window.root.OnKey(
    {.key = Key::kSpace, .modifiers = {.shift = true, .control = true}, .pressed = false});
  REQUIRE(got);
  CHECK(got->shift);
  CHECK(!got->control);
}

TEST_CASE("a click handler is made of any function, and is empty without one") {
  CHECK_FALSE(ClickHandler());
  CHECK_FALSE(ClickHandler(nullptr));
  CHECK_FALSE(ClickHandler(std::function<void()>()));
  CHECK_FALSE(ClickHandler(std::function<void(const Click&)>()));
  CHECK(ClickHandler(DoNothing));
  CHECK(ClickHandler([] { return 1; }));
  CHECK(ClickHandler([](Click /*click*/) {}));
  // As an app that wraps a Button may do with its options.
  int calls = 0;
  const ButtonOptions options{.on_click = [&calls] { ++calls; }};
  options.on_click();
  const std::function<void()> plain = options.on_click;
  plain();
  CHECK(calls == 2);
  const ClickHandler copied = ClickHandler(DoNothing);
  CHECK(ClickHandler(copied));
}

TEST_CASE("a selected Clickable has a background, which the app may choose") {
  constexpr Color kBlue{.blue = 1};
  const Signal<bool> selected{false};
  ClickableOptions options{.selected = selected, .radius = 3};
  Color shown = kLightTheme.selected_row;
  Color hovered = kLightTheme.button_hovered;
  SUBCASE("of the theme") {}
  SUBCASE("of the app") {
    options.selected_fill = kRed;
    options.hover_fill = kBlue;
    shown = kRed;
    hovered = kBlue;
  }
  TestWindow window(
    Column({.align = Align::kStart},
           Clickable(std::move(options), Box({.width = 60, .height = 20}, Text("")))));
  const auto back = [&window] {
    const Frame frame = window.Paint();
    const auto* rect = frame.items.empty() ? nullptr : std::get_if<RoundedRect>(frame.items.data());
    return rect != nullptr ? *rect : RoundedRect{.fill = {.alpha = 0}};
  };
  CHECK(back().fill.alpha == 0);
  selected.set(true);
  CHECK(back().fill == shown);
  CHECK(back().radius == 3);
  Send(window, PointerAction::kMove, 5, 5);
  CHECK(back().fill != shown);
  selected.set(false);
  CHECK(back().fill == hovered);
}

TEST_CASE("a HoverArea follows the pointer, also over a button in it") {
  const Signal<bool> hovered{false};
  const Signal<bool> shown{true};
  TestWindow window(Column({.align = Align::kStart}, If(shown, [hovered] {
                             return HoverArea(hovered,
                                              Row({}, Box({.width = 40, .height = 20}, Text("")),
                                                  Button({.label = "x"})));
                           })));
  window.Paint();
  const auto move = [&](float x, float y) {
    Send(window, PointerAction::kMove, x, y);
    window.host.RunTasks();
    return hovered.Peek();
  };
  CHECK(move(5, 5));
  CHECK(move(45, 5));
  CHECK_FALSE(move(5, 60));
  CHECK(move(5, 5));
  SUBCASE("the pointer leaves the window") {
    Send(window, PointerAction::kLeave, 0, 0);
    window.host.RunTasks();
    CHECK_FALSE(hovered.Peek());
  }
  SUBCASE("it goes away") {
    shown.set(false);
    window.host.RunTasks();
    CHECK_FALSE(hovered.Peek());
  }
}

TEST_CASE("a HoverArea works in the rows of a list, which takes the pointer itself") {
  const std::vector<Signal<bool>> hovered{Signal<bool>(false), Signal<bool>(false)};
  const Signal<std::vector<int>> items{std::vector<int>{0, 1}};
  const Signal<std::optional<int>> selected{std::nullopt};
  TestWindow window(ListView(
    items, [](int item) { return item; },
    [&hovered](const Signal<int>& item) {
      return HoverArea(hovered.at(static_cast<size_t>(item.Peek())), Box({.height = 30}, Text("")));
    },
    {.selected = selected}));
  window.Paint();
  const auto over = [&] {
    window.Paint();
    window.host.RunTasks();
    return std::pair(hovered[0].Peek(), hovered[1].Peek());
  };
  Send(window, PointerAction::kMove, 20, 15);
  CHECK(over() == std::pair(true, false));
  Send(window, PointerAction::kMove, 20, 45);
  CHECK(over() == std::pair(false, true));
  Send(window, PointerAction::kMove, 20, 15);
  items.set({1});  // The other row comes under the resting pointer.
  CHECK(over() == std::pair(false, true));
  items.set({});
  CHECK(over() == std::pair(false, false));
}

TEST_CASE("a HoverArea can change what is under the resting pointer") {
  const Signal<bool> hovered{false};
  int changes = 0;
  const auto content = [hovered] {
    return HoverArea(
      hovered,
      Row({},
          If([hovered] { return !hovered.get(); },
             [] { return Box({.width = 40, .height = 20}, Text("")); }),
          If(hovered, [] { return Clickable({}, Box({.width = 40, .height = 20}, Text(""))); })));
  };
  Element root = Column({.align = Align::kStart}, content());
  SUBCASE("in a plain layout") {}
  SUBCASE("in a row of a list") {
    root = ListView(Signal<std::vector<int>>(std::vector{0}), std::identity(),
                    [content](const Signal<int>& /*item*/) { return content(); },
                    {.selected = Signal<std::optional<int>>{std::nullopt}});
  }
  TestWindow window(std::move(root));
  window.Paint();
  const Effect count([hovered, &changes] {
    hovered.get();
    ++changes;
  });
  const auto settle = [&window] {
    for (int i = 0; i < 5; ++i) {
      window.Paint();
      window.host.RunTasks();
    }
  };
  Send(window, PointerAction::kMove, 20, 10);
  settle();
  CHECK(hovered.Peek());
  CHECK(changes == 2);
  Send(window, PointerAction::kMove, 20, 200);
  settle();
  CHECK_FALSE(hovered.Peek());
  CHECK(changes == 3);
}

}  // namespace
}  // namespace mimikit
