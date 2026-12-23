// Segmented.

#include <limits>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

std::vector<std::string> Items() { return {"One", "Two", "Three"}; }

std::vector<RoundedRect> Rects(const Frame& frame) {
  std::vector<RoundedRect> rects;
  for (const FrameItem& item : frame.items) {
    if (const auto* rect = std::get_if<RoundedRect>(&item)) {
      rects.push_back(*rect);
    }
  }
  return rects;
}

std::vector<Color> TextColors(const Frame& frame) {
  std::vector<Color> colors;
  for (const GlyphRun& run : Runs(frame)) {
    colors.push_back(run.color);
  }
  return colors;
}

struct SegmentedWindow {
  explicit SegmentedWindow(SegmentedOptions options)
      : selected(options.selected),
        window(Column({.align = Align::kStart}, Segmented(std::move(options)))) {
    window.Paint(400, 100);
    window.root.OnFocusChange(true);
  }

  // The middle of the segment at `index`, which this chooses for a moment to find it.
  Point Middle(int index) {
    const int before = selected.Peek();
    selected.set(index);
    const Rect rect = Rects(window.Paint(400, 100)).at(1).rect;
    selected.set(before);
    window.Paint(400, 100);
    return {.x = rect.x + (rect.width / 2), .y = rect.y + (rect.height / 2)};
  }

  int After(Key key) {
    Down(window, key);
    return selected.Peek();
  }

  Signal<int> selected;
  TestWindow window;
};

TEST_CASE("a click chooses a segment, and marks only that one") {
  const Signal<int> selected(0);
  SegmentedWindow s({.items = Items(), .selected = selected});
  const Point first = s.Middle(0);
  const Point last = s.Middle(2);
  CHECK(last.x > first.x);
  Press(s.window, last.x, last.y);
  CHECK(selected.Peek() == 0);
  Release(s.window, last.x, last.y);
  CHECK(selected.Peek() == 2);

  Send(s.window, PointerAction::kLeave, 0, 0);
  s.window.root.OnFocusChange(false);
  const auto rects = Rects(s.window.Paint(400, 100));
  REQUIRE(rects.size() == 2);  // The frame and the chosen one.
  CHECK(Contains(rects[1].rect, last));
  CHECK(TextColors(s.window.Paint(400, 100)) ==
        std::vector{kLightTheme.secondary_text, kLightTheme.secondary_text, kLightTheme.text});
}

TEST_CASE("a press that ends on another segment or between two chooses none") {
  const Signal<int> selected(0);
  SegmentedWindow s({.items = Items(), .selected = selected});
  const Point second = s.Middle(1);
  const Point last = s.Middle(2);
  Press(s.window, second.x, second.y);
  Release(s.window, last.x, last.y);
  CHECK(selected.Peek() == 0);
  Press(s.window, last.x, 1);  // On the frame.
  Release(s.window, last.x, 1);
  CHECK(selected.Peek() == 0);
}

TEST_CASE("another button during a press does not change what is pressed") {
  const Signal<int> selected(0);
  SegmentedWindow s({.items = Items(), .selected = selected});
  const Point second = s.Middle(1);
  const Point last = s.Middle(2);
  Press(s.window, second.x, second.y);
  Send(s.window, PointerAction::kPress, last.x, last.y, PointerButton::kSecondary);
  Release(s.window, last.x, last.y);
  CHECK(selected.Peek() == 0);
}

TEST_CASE("the segment under the pointer is marked, and moves within it paint nothing") {
  SegmentedWindow s({.items = Items(), .selected = Signal(0)});
  const Point second = s.Middle(1);
  const Point last = s.Middle(2);
  Send(s.window, PointerAction::kMove, second.x, second.y);
  auto rects = Rects(s.window.Paint(400, 100));
  REQUIRE(rects.size() == 3);
  CHECK(Contains(rects[2].rect, second));
  s.window.host.invalidations = 0;
  Send(s.window, PointerAction::kMove, second.x + 1, second.y);
  CHECK(s.window.host.invalidations == 0);
  Send(s.window, PointerAction::kMove, last.x, last.y);
  CHECK(s.window.host.invalidations == 1);
  rects = Rects(s.window.Paint(400, 100));
  REQUIRE(rects.size() == 3);
  CHECK(Contains(rects[2].rect, last));
}

TEST_CASE("the keys choose the segment beside, up to the ends") {
  SegmentedWindow s({.items = Items(), .selected = Signal(1)});
  Down(s.window, Key::kTab);
  CHECK(s.After(Key::kRight) == 2);
  CHECK(s.After(Key::kRight) == 2);
  CHECK(s.After(Key::kLeft) == 1);
  CHECK(s.After(Key::kHome) == 0);
  CHECK(s.After(Key::kLeft) == 0);
  CHECK(s.After(Key::kEnd) == 2);
  CHECK(s.After(Key::kSpace) == 2);
  // Without a chosen one, or with one that is not there.
  s.selected.set(-1);
  CHECK(s.After(Key::kRight) == 0);
  s.selected.set(-1);
  CHECK(s.After(Key::kLeft) == 0);
  s.selected.set(std::numeric_limits<int>::max());
  CHECK(s.After(Key::kRight) == 2);
  s.selected.set(std::numeric_limits<int>::min());
  CHECK(s.After(Key::kLeft) == 0);
  s.selected.set(9);
  CHECK(Rects(s.window.Paint(400, 100)).size() == 1);
  CHECK(s.After(Key::kLeft) == 2);
}

TEST_CASE("a disabled segmented control ignores input and is grey") {
  const Signal<int> selected(0);
  SegmentedWindow s({.items = Items(), .selected = selected, .disabled = true});
  const Point last = s.Middle(2);
  s.window.host.invalidations = 0;
  Send(s.window, PointerAction::kMove, last.x, last.y);
  CHECK(s.window.host.invalidations == 0);
  Press(s.window, last.x, last.y);
  Release(s.window, last.x, last.y);
  Down(s.window, Key::kTab);
  CHECK(s.After(Key::kRight) == 0);
  CHECK(TextColors(s.window.Paint(400, 100)) == std::vector(3, kLightTheme.disabled_text));
}

TEST_CASE("a segmented control without items takes no input") {
  SegmentedWindow s({});
  Down(s.window, Key::kTab);
  CHECK(s.After(Key::kRight) == -1);
  Press(s.window, 2, 2);
  Release(s.window, 2, 2);
  CHECK(s.selected.Peek() == -1);
}

}  // namespace
}  // namespace mimikit
