// LoadingLine.

#include <chrono>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

using std::chrono::milliseconds;

// The line, and the streak over it if there is one.
std::vector<RoundedRect> Lines(const Frame& frame) {
  std::vector<RoundedRect> rects;
  for (const FrameItem& item : frame.items) {
    if (const auto* rect = std::get_if<RoundedRect>(&item)) {
      rects.push_back(*rect);
    }
  }
  return rects;
}

TEST_CASE("a loading line at rest is a separator and asks for no frames") {
  TestWindow line(Column({}, LoadingLine({})));
  TestWindow separator(Column({}, Separator()));
  line.Paint();
  line.host.invalidations = 0;
  const std::vector<RoundedRect> drawn = Lines(line.Paint());
  const std::vector<RoundedRect> expected = Lines(separator.Paint());
  REQUIRE(drawn.size() == 1);
  REQUIRE(expected.size() == 1);
  CHECK(drawn[0].rect == expected[0].rect);
  CHECK(drawn[0].fill == expected[0].fill);
  CHECK(line.host.invalidations == 0);
}

TEST_CASE("the streak of a loading line goes to the right, over and over, within the line") {
  const Signal<bool> active(false);
  TestWindow window(Column({}, LoadingLine({.active = active})));
  const Rect line = Lines(window.Paint())[0].rect;
  active.set(true);
  CHECK(Lines(window.Paint()).size() == 1);  // Its head is still at the edge.

  window.host.now += milliseconds(600);
  window.host.invalidations = 0;
  const std::vector<RoundedRect> middle = Lines(window.Paint());
  CHECK(window.host.invalidations == 1);
  REQUIRE(middle.size() == 2);
  CHECK(middle[1].rect.x == doctest::Approx(line.width * 0.3).epsilon(0.02));
  CHECK(middle[1].rect.width == doctest::Approx(line.width * 0.4).epsilon(0.02));
  CHECK(middle[1].rect.y == line.y);
  CHECK(middle[1].rect.height == line.height);
  CHECK(middle[1].fill.alpha == 0);
  REQUIRE(middle[1].fill_end);
  CHECK(middle[1].fill_end->alpha == doctest::Approx(1));
  CHECK(middle[1].fill_across);

  // Near the end, only the tail is left, and it is not at its brightest.
  window.host.now += milliseconds(500);
  const std::vector<RoundedRect> end = Lines(window.Paint());
  REQUIRE(end.size() == 2);
  CHECK(end[1].rect.x + end[1].rect.width == doctest::Approx(line.width));
  CHECK(end[1].fill_end->alpha < 0.5);

  // The next pass, where only the head is there.
  window.host.now += milliseconds(200);
  const std::vector<RoundedRect> again = Lines(window.Paint());
  REQUIRE(again.size() == 2);
  CHECK(again[1].rect.x == 0);
  CHECK(again[1].fill.alpha > 0.5);
}

TEST_CASE("a loading line finishes its pass, also if it was active for less than a frame") {
  const Signal<bool> active(false);
  TestWindow window(Column({}, LoadingLine({.active = active})));
  window.Paint();
  active.set(true);
  active.set(false);
  window.host.now += milliseconds(600);
  CHECK(Lines(window.Paint()).size() == 2);
  window.host.now += milliseconds(600);
  window.host.invalidations = 0;
  CHECK(Lines(window.Paint()).size() == 1);
  CHECK(window.host.invalidations == 0);

  // From the start again.
  active.set(true);
  window.host.now += milliseconds(60);
  const std::vector<RoundedRect> lines = Lines(window.Paint());
  REQUIRE(lines.size() == 2);
  CHECK(lines[1].rect.x == 0);
}

TEST_CASE("a loading line that is active from the start begins at the left") {
  TestWindow window(Column({}, LoadingLine({.active = true})));
  window.host.now += milliseconds(12345);
  CHECK(Lines(window.Paint()).size() == 1);
  window.host.now += milliseconds(60);
  const std::vector<RoundedRect> lines = Lines(window.Paint());
  REQUIRE(lines.size() == 2);
  CHECK(lines[1].rect.x == 0);
}

TEST_CASE("a loading line out of view asks for no frames, and later begins at the left again") {
  const Signal<bool> active(true);
  TestWindow window(Scroll(Column({}, LoadingLine({.active = active}), Probed(10, 500).element),
                           {.scrollbar = ScrollbarMode::kHidden}));
  window.Paint();
  window.root.OnScroll({.position = {.x = 50, .y = 50}, .delta = {.y = 100}});
  window.Paint();
  window.host.invalidations = 0;
  window.Paint();
  CHECK(window.host.invalidations == 0);

  active.set(false);
  window.host.now += milliseconds(1900);
  active.set(true);
  window.root.OnScroll({.position = {.x = 50, .y = 50}, .delta = {.y = -100}});
  window.host.now += milliseconds(60);
  const std::vector<RoundedRect> lines = Lines(window.Paint());
  REQUIRE(lines.size() == 3);  // With that of the Probe.
  CHECK(lines[1].rect.x == 0);
  CHECK(lines[1].rect.width < 20);
}

TEST_CASE("a loading line is a progress bar that is only visible while active") {
  const Signal<bool> active(false);
  TestWindow window(
    Column({}, LoadingLine({.active = active, .accessible_name = "Checking for mail"})));
  window.Paint();
  const auto node = [&window] {
    const AccessibleTree tree = window.root.GetAccessibleTree();
    REQUIRE(tree.nodes.size() == 2);
    return tree.nodes[1];
  };
  CHECK(node().role == Role::kProgressBar);
  CHECK(node().name == "Checking for mail");
  CHECK(!node().states.visible);
  active.set(true);
  window.Paint();
  CHECK(node().states.visible);
  CHECK(!node().value);
}

}  // namespace
}  // namespace mimikit
