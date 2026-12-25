#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// Children of these sizes, whose probes are added to `probes`.
std::vector<Element> Children(std::vector<Probe*>& probes, const std::vector<Size>& sizes) {
  std::vector<Element> list;
  for (const Size size : sizes) {
    Probed probed(size.width, size.height);
    probes.push_back(probed.probe);
    list.push_back(std::move(probed.element));
  }
  return list;
}

TEST_CASE("a wrap goes on in a new line where a child does not fit") {
  std::vector<Probe*> probes;
  Probed below(5, 5);
  const Probe* after = below.probe;
  TestWindow window(Column(
    {},
    Wrap({.gap = 10, .line_gap = 4, .padding = 5}, Children(probes, {{90, 20}, {90, 10}, {30, 8}})),
    std::move(below.element)));
  window.Paint();
  // The first two take 190 with the gap, all the width there is.
  CHECK(probes[0]->bounds() == Rect{5, 5, 90, 20});
  CHECK(probes[1]->bounds() == Rect{105, 10, 90, 10});
  CHECK(probes[2]->bounds() == Rect{5, 29, 30, 8});
  CHECK(after->bounds().y == 42);
  window.Paint(189);
  CHECK(probes[1]->bounds() == Rect{5, 29, 90, 10});
  CHECK(probes[2]->bounds() == Rect{105, 30, 30, 8});
}

TEST_CASE("the gap of a wrap is also that between its lines") {
  std::vector<Probe*> probes;
  TestWindow window(Wrap({.gap = 6}, Children(probes, {{150, 20}, {150, 20}})));
  window.Paint();
  CHECK(probes[1]->bounds().y == 26);
}

TEST_CASE("align and justify place the children of each line of a wrap") {
  const auto place = [](Align align, Justify justify) {
    std::vector<Probe*> probes;
    TestWindow window(
      Wrap({.align = align, .justify = justify}, Children(probes, {{80, 20}, {80, 10}, {80, 30}})));
    window.Paint();
    return std::pair(probes[1]->bounds(), probes[2]->bounds());
  };
  CHECK(place(Align::kStart, Justify::kStart) ==
        std::pair(Rect{80, 0, 80, 10}, Rect{0, 20, 80, 30}));
  CHECK(place(Align::kCenter, Justify::kCenter) ==
        std::pair(Rect{100, 5, 80, 10}, Rect{60, 20, 80, 30}));
  CHECK(place(Align::kEnd, Justify::kEnd) ==
        std::pair(Rect{120, 10, 80, 10}, Rect{120, 20, 80, 30}));
  CHECK(place(Align::kStretch, Justify::kStart).first == Rect{80, 0, 80, 20});
}

TEST_CASE("a text that is wider than the line of a wrap is broken") {
  const std::string words = "one two three four five six seven eight nine ten";
  Probed below(5, 5);
  const Probe* after = below.probe;
  TestWindow window(Column({}, Wrap({}, Text(words)), std::move(below.element)));
  window.Paint(100);
  CHECK(after->bounds().y == TextSize(words, 100).height);
}

TEST_CASE("a wrap in a row shrinks to its widest child, and is one line without a limit") {
  std::vector<Probe*> probes;
  SUBCASE("in a row") {
    Probed rest(150, 10);
    const Probe* after = rest.probe;
    TestWindow window(
      Row({}, Wrap({}, Children(probes, {{40, 10}, {40, 10}})), std::move(rest.element)));
    window.Paint();
    CHECK(after->bounds().x == 50);
    CHECK(probes[1]->bounds() == Rect{0, 10, 40, 10});
  }
  SUBCASE("in a scroll to the side") {
    TestWindow window(
      Scroll(Wrap({}, Children(probes, {{150, 10}, {150, 10}})), {.horizontal = true}));
    window.Paint();
    CHECK(probes[1]->bounds() == Rect{150, 0, 150, 10});
  }
}

TEST_CASE("a wrap sees through For, and Percent is of all of its width") {
  const Signal<std::vector<int>> items{{1, 2}};
  const auto key = [](int item) { return item; };
  std::vector<Probe*> probes;
  Probed half(10, 10);
  const Probe* part = half.probe;
  TestWindow window(Wrap({.align = Align::kStart}, Percent(std::move(half.element), 50),
                         For(items, key, [&probes](const Signal<int>& /*item*/) {
                           Probed probed(60, 10);
                           probes.push_back(probed.probe);
                           return std::move(probed.element);
                         })));
  window.Paint();
  CHECK(part->bounds() == Rect{0, 0, 100, 10});
  CHECK(probes[0]->bounds() == Rect{100, 0, 60, 10});
  CHECK(probes[1]->bounds() == Rect{0, 10, 60, 10});
  items.set({2});
  window.Paint();
  CHECK(probes[1]->bounds() == Rect{100, 0, 60, 10});
}

TEST_CASE("an empty wrap takes its padding") {
  Probed below(5, 5);
  const Probe* after = below.probe;
  TestWindow window(Column({}, Wrap({.gap = 5, .padding = 3}), std::move(below.element)));
  window.Paint();
  CHECK(after->bounds().y == 6);
}

}  // namespace
}  // namespace mimikit
