// Stack.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

constexpr Color kGreen{.green = 1};
constexpr Color kBlue{.blue = 1};

Element Filled(Color color, float width, float height) {
  return Box({.fill = color, .width = width, .height = height}, Column({}));
}

// Where a small child is on a large one.
Rect Placed(StackOptions options) {
  Probed probed(20, 10);
  const Probe* probe = probed.probe;
  TestWindow window(Column({.align = Align::kStart},
                           Stack(options, Filled(kRed, 100, 50), std::move(probed.element))));
  window.Paint();
  return probe->bounds();
}

TEST_CASE("a stack is as large as its largest child on each side, and draws the last one on top") {
  Probed around(Stack({}, Filled(kRed, 80, 10), Filled(kGreen, 20, 40)));
  const Probe* probe = around.probe;
  TestWindow window(Column({.align = Align::kStart}, std::move(around.element)));
  const Frame frame = window.Paint();
  CHECK(probe->bounds() == Rect{.width = 80, .height = 40});
  REQUIRE(frame.items.size() == 3);  // The first is the probe.
  CHECK(std::get<RoundedRect>(frame.items[1]).fill == kRed);
  CHECK(std::get<RoundedRect>(frame.items[2]).fill == kGreen);
}

TEST_CASE("the children of a stack are stretched, or go where the options say") {
  CHECK(Placed({}) == Rect{.width = 100, .height = 50});
  CHECK(Placed({.horizontal = Align::kStart, .vertical = Align::kStart}) ==
        Rect{.width = 20, .height = 10});
  CHECK(Placed({.horizontal = Align::kCenter, .vertical = Align::kEnd}) ==
        Rect{.x = 40, .y = 40, .width = 20, .height = 10});
  CHECK(Placed({.horizontal = Align::kEnd, .vertical = Align::kStretch}) ==
        Rect{.x = 80, .width = 20, .height = 50});
}

TEST_CASE("a text in a stack wraps at the width that the stack may have") {
  const std::string words = "some words that wrap";
  Probed around(Stack({}, Text(words)));
  const Probe* probe = around.probe;
  TestWindow window(Column({}, std::move(around.element)));
  window.Paint(60, 200);
  CHECK(probe->bounds().height == TextSize(words, 60).height);
  CHECK(probe->bounds().height > LineHeight());
}

TEST_CASE("a stack in a row shrinks to what its widest child needs") {
  Probed around(Stack({}, Text("some words"), Filled(kRed, 30, 10)));
  const Probe* probe = around.probe;
  TestWindow window(Row({}, std::move(around.element), Filled(kGreen, 90, 10)));
  window.Paint(100, 100);
  CHECK(probe->bounds().width == doctest::Approx(Width("words")));
}

TEST_CASE("a stack sees through If and For, whose content it stacks too") {
  const Signal<bool> shown{false};
  const Signal<std::vector<int>> items{std::vector{1, 2}};
  Probed around(Stack({}, Filled(kRed, 50, 20), If(shown, [] { return Filled(kBlue, 60, 30); }),
                      For(
                        items, [](int item) { return item; },
                        [](const Signal<int>&) { return Filled(kGreen, 10, 25); })));
  const Probe* probe = around.probe;
  TestWindow window(Column({.align = Align::kStart}, std::move(around.element)));
  Frame frame = window.Paint();
  CHECK(probe->bounds() == Rect{.width = 50, .height = 25});
  CHECK(mimikit::Filled(frame, kGreen) == std::vector(2, Rect{.width = 10, .height = 25}));
  shown.set(true);
  frame = window.Paint();
  CHECK(probe->bounds() == Rect{.width = 60, .height = 30});
  CHECK(mimikit::Filled(frame, kBlue).size() == 1);
}

// A click at a point says which of the clickable children got it.
struct Clicks {
  Element Target(const std::string& name, float width, float height) {
    return Clickable({.on_click = [this, name] { log.push_back(name); }},
                     Box({.width = width, .height = height}, Column({})));
  }
  Log At(TestWindow& window, float x, float y) {
    log.clear();
    Press(window, x, y);
    Release(window, x, y);
    return log;
  }

  Log log;
};

TEST_CASE("a click goes to the uppermost child, and through the empty room of what places others") {
  Clicks clicks;
  TestWindow window(Column({.align = Align::kStart},
                           Stack({}, clicks.Target("below", 100, 60),
                                 Column({.align = Align::kEnd},
                                        Box({.padding = Insets::All(5)},
                                            Row({}, Stack({}, clicks.Target("above", 20, 20))))))));
  window.Paint();
  CHECK(clicks.At(window, 80, 10) == Log{"above"});
  CHECK(clicks.At(window, 97, 10) == Log{"below"});  // The padding.
  CHECK(clicks.At(window, 10, 50) == Log{"below"});
  CHECK(clicks.At(window, 150, 10).empty());
}

TEST_CASE("what shows or does something takes the click from what lies below") {
  Clicks clicks;
  const auto stacked = [&clicks](Element above) {
    TestWindow window(Column({.align = Align::kStart},
                             Stack({}, clicks.Target("below", 100, 60), std::move(above))));
    window.Paint();
    return clicks.At(window, 90, 50);
  };
  CHECK(stacked(Column({})) == Log{"below"});
  CHECK(stacked(Box({.border = kRed}, Column({}))) == Log{"below"});
  CHECK(stacked(Box({.fill = kRed}, Column({}))).empty());
  CHECK(stacked(Column({}, Grow(Box({.fill = kRed}, Column({}))))).empty());
  CHECK(stacked(Scroll(Column({}))).empty());
  CHECK(stacked(Clickable({.disabled = true}, Column({}))).empty());
}

TEST_CASE("the empty room of what an If shows lets a click through, and an open dialog does not") {
  Clicks clicks;
  const Signal<bool> open{false};
  TestWindow window(
    Stack({}, clicks.Target("below", 100, 60),
          If(true, [] { return Column({}, Box({.height = 10}, Column({}))); }),
          Dialog({.open = open}, [&clicks] { return clicks.Target("in", 50, 50); })));
  window.Paint(400, 300);
  CHECK(clicks.At(window, 200, 150) == Log{"below"});
  open.set(true);
  window.Paint(400, 300);
  CHECK(clicks.At(window, 200, 150) == Log{"in"});
  CHECK(clicks.At(window, 5, 5).empty());
  open.set(false);
  window.Paint(400, 300);
  CHECK(clicks.At(window, 200, 150) == Log{"below"});
}

TEST_CASE("the wheel gets through the empty room of a child to a scroll below it") {
  std::unique_ptr<Widget> scroll = Scroll(Column({}, Box({.height = 500}, Column({})))).Take();
  const Widget* view = scroll.get();
  TestWindow window(Stack({}, Element(std::move(scroll)), Column({}, Text("above"))));
  window.Paint();
  window.root.OnScroll({.position = {.x = 50, .y = 80}, .delta = {.y = 30}});
  CHECK(view->scroll_offset().y == 30);
}

TEST_CASE("Tab goes through the children of a stack in their order") {
  Log log;
  TestWindow window(Stack({}, Element(std::make_unique<Control>(&log, "first")),
                          Element(std::make_unique<Control>(&log, "second"))));
  window.Paint();
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  Down(window, Key::kTab);
  CHECK(log == Log{"first ring", "first blur", "second ring"});
}

TEST_CASE("Shortcuts and a HoverArea let the pointer through where their child does") {
  int clicks = 0;
  const Signal<bool> hovered{false};
  Element card = Column({.align = Align::kStart}, Text("card"));
  SUBCASE("Shortcuts") { card = Shortcuts({}, std::move(card)); }
  SUBCASE("a HoverArea") { card = HoverArea(hovered, std::move(card)); }
  TestWindow window(
    Stack({}, Clickable({.on_click = [&clicks] { ++clicks; }}, Text("below")), std::move(card)));
  window.Paint();
  Press(window, 150, 80);
  Release(window, 150, 80);
  CHECK(clicks == 1);
  Press(window, 5, 5);
  Release(window, 5, 5);
  CHECK(clicks == 1);
}

}  // namespace
}  // namespace mimikit
