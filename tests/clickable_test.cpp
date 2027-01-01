#include <algorithm>
#include <chrono>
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

using std::chrono_literals::operator""ms;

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

// A HoverArea with an `idle_after` of a second, around a slider and a menu button in a player.
struct IdleFixture {
  IdleFixture()
      : window(Column(
          {.align = Align::kStart},
          HoverArea(
            {.hovered = hovered, .idle_after = 1000ms},
            Row({}, Box({.width = 40, .height = 20}, Text("")), Button({.label = "Hold"}),
                MenuButton(
                  {.label = "Menu", .items = [] { return std::vector<MenuItem>{{.label = "x"}}; }}),
                Dialog({.open = dialog, .accessible_name = "d"}, [] { return Text("d"); }))))) {
    window.root.OnFocusChange(true);
    window.host.now += 5000ms;
    window.Paint(400, 200);
  }

  bool Move(float x, float y) {
    Send(window, PointerAction::kMove, x, y);
    return Settle();
  }
  // Lets the time pass, with a frame whenever one is due as the event loop has it.
  bool Wait(std::chrono::milliseconds time) {
    const auto end = window.host.now + time;
    std::vector<std::chrono::steady_clock::time_point>& due = window.host.wakeups;
    while (!due.empty() && std::ranges::min(due) <= end) {
      const auto next = std::ranges::min_element(due);
      window.host.now = std::max(window.host.now, *next);
      due.erase(next);
      ++frames;
      Settle();
    }
    window.host.now = end;
    return hovered.Peek();
  }
  bool Settle() {
    window.Paint(400, 200);
    window.host.RunTasks();
    return hovered.Peek();
  }

  Signal<bool> hovered{false};
  Signal<bool> dialog{false};
  int frames = 0;  // Those that a timer asked for.
  TestWindow window;
};

TEST_CASE("a HoverArea can tell that the pointer rests") {
  IdleFixture f;
  CHECK_FALSE(f.Wait(5000ms));
  CHECK(f.frames == 0);
  CHECK(f.Move(5, 5));
  CHECK(f.Wait(999ms));
  CHECK_FALSE(f.Wait(1ms));
  CHECK(f.frames == 1);
  // It wakes nobody while nothing moves, whatever is painted meanwhile.
  CHECK_FALSE(f.Settle());
  CHECK_FALSE(f.Wait(60'000ms));
  CHECK(f.frames == 1);
  CHECK(f.Move(6, 5));
  // Many moves need no more than a frame for each `idle_after`.
  for (int i = 0; i < 50; ++i) {
    CHECK(f.Wait(100ms));
    CHECK(f.Move(5 + static_cast<float>(i % 7), 5));
  }
  CHECK(f.frames <= 7);
  CHECK(f.Wait(900ms));
  CHECK_FALSE(f.Wait(100ms));
  CHECK(f.Move(6, 5));
  CHECK_FALSE(f.Move(5, 150));
  CHECK(f.Move(6, 5));
  Send(f.window, PointerAction::kLeave, 0, 0);
  CHECK_FALSE(f.Settle());
}

TEST_CASE("the pointer does not rest while something is held or open") {
  IdleFixture f;
  f.Move(60, 10);
  SUBCASE("a button") {
    Press(f.window, 60, 10);
    CHECK(f.Wait(10'000ms));
    CHECK(f.Move(60, 150));
    CHECK(f.frames <= 1);
    Release(f.window, 60, 150);
  }
  SUBCASE("a menu") {
    f.Move(110, 10);
    ClickAt(f.window, 110, 10);
    REQUIRE(f.window.host.popups.size() == 1);
    // The window system has the pointer in the popup.
    Send(f.window, PointerAction::kLeave, 0, 0);
    CHECK(f.Wait(10'000ms));
    f.window.root.OnPopupClosed();
  }
  SUBCASE("a dialog") {
    f.dialog.set(true);
    f.Settle();
    CHECK(f.Wait(10'000ms));
    f.dialog.set(false);
  }
  // Then the time starts anew, also if the pointer does not come back.
  CHECK(f.Settle());
  CHECK(f.Wait(900ms));
  CHECK_FALSE(f.Wait(100ms));
  const int frames = f.frames;
  CHECK_FALSE(f.Wait(10'000ms));
  CHECK(f.frames == frames);
}

TEST_CASE("an area that goes while the pointer is elsewhere leaves nothing behind") {
  const Signal<bool> shown{true};
  const Signal<bool> hovered{false};
  TestWindow window(Column({.align = Align::kStart}, If(shown, [hovered] {
                             return HoverArea({.hovered = hovered, .idle_after = 1000ms},
                                              Button({.label = "x"}));
                           })));
  window.Paint();
  Press(window, 5, 5);
  Send(window, PointerAction::kMove, 5, 80);
  Release(window, 5, 80);
  window.Paint();
  window.host.RunTasks();
  CHECK(hovered.Peek());  // For a moment.
  shown.set(false);
  window.host.RunTasks();
  CHECK_FALSE(hovered.Peek());
}

TEST_CASE("an area that goes before the app has heard of the pointer leaves nothing behind") {
  const Signal<bool> hovered{false};
  std::optional<std::chrono::milliseconds> idle_after;
  SUBCASE("with a time") { idle_after = 1000ms; }
  SUBCASE("without one") {}
  std::optional<TestWindow> window(std::in_place,
                                   HoverArea({.hovered = hovered, .idle_after = idle_after},
                                             Box({.width = 40, .height = 20}, Text(""))));
  window->Paint();
  Send(*window, PointerAction::kMove, 5, 5);
  SUBCASE("the window goes before its tasks") {
    std::vector<std::move_only_function<void()>> tasks = std::move(window->host.tasks);
    window.reset();
    for (std::move_only_function<void()>& task : tasks) {
      task();
    }
  }
  SUBCASE("the window goes after them") {
    window->host.RunTasks();
    CHECK(hovered.Peek());
    window.reset();
  }
  CHECK_FALSE(hovered.Peek());
}

TEST_CASE("areas that share a signal tell it in the order of the pointer") {
  const Signal<bool> hovered{false};
  const auto area = [&hovered] {
    return HoverArea(hovered, Box({.width = 40, .height = 20}, Text("")));
  };
  TestWindow window(Column({.align = Align::kStart}, area(), area()));
  window.Paint();
  for (const float y : {30.0F, 10.0F, 30.0F}) {
    Send(window, PointerAction::kMove, 5, y);
  }
  window.host.RunTasks();
  CHECK(hovered.Peek());
  Send(window, PointerAction::kMove, 5, 80);
  window.host.RunTasks();
  CHECK_FALSE(hovered.Peek());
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
