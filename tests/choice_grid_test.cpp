// ChoiceGrid.

#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// The place of an item is how blue it is.
Color ColorAt(int place) { return {.blue = 0.1F * static_cast<float>(place + 1)}; }

std::vector<ChoiceItem> Items(int count, float width = 20, float height = 20) {
  std::vector<ChoiceItem> items;
  items.reserve(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    items.push_back({.name = "item " + std::to_string(i), .content = [i, width, height] {
                       return Column(
                         {.align = Align::kStart},
                         Box({.fill = ColorAt(i), .width = width, .height = height}, Column({})));
                     }});
  }
  return items;
}

struct Grid {
  explicit Grid(ChoiceGridOptions options, float width = 200)
      : selected(options.selected),
        width(width),
        window(Column({.align = Align::kStart}, ChoiceGrid(std::move(options)))) {
    Paint();
  }

  Frame Paint() { return window.Paint(width, 300); }
  Rect Area(int place) { return Filled(Paint(), ColorAt(place)).at(0); }
  void Focus() {
    window.root.OnFocusChange(true);
    Down(window, Key::kTab);
  }
  int After(Key key) {
    Down(window, key);
    return selected.Peek();
  }
  void Click(int place) {
    const Rect area = Area(place);
    Press(window, area.x + 5, area.y + 5);
    Release(window, area.x + 5, area.y + 5);
  }
  // The colors of the lines around items and the grid.
  std::vector<Color> Lines() {
    std::vector<Color> lines;
    const Frame frame = Paint();
    for (const FrameItem& item : frame.items) {
      if (const auto* rect = std::get_if<RoundedRect>(&item);
          rect != nullptr && rect->border_width > 0) {
        lines.push_back(rect->border_color);  // NOLINT(performance-inefficient-vector-operation)
      }
    }
    return lines;
  }

  Signal<int> selected;
  float width;
  TestWindow window;
};

TEST_CASE("the items of a grid with columns share its width evenly") {
  Grid grid({.items = Items(5), .columns = 3, .gap = 10, .show_names = false});
  // 200 without the room for the ring, 8, and two gaps, is 172 for three.
  const float step = (172.0F / 3) + 10;
  const Rect first = grid.Area(0);
  CHECK(first == Rect{.x = 8, .y = 8, .width = 20, .height = 20});
  CHECK(grid.Area(2).x == std::round(8 + (2 * step)));
  CHECK(grid.Area(2).y == 8);
  CHECK(grid.Area(3).x == 8);
  CHECK(grid.Area(3).y == 8 + 28 + 10);
  CHECK(grid.Area(4).x == std::round(8 + step));
}

TEST_CASE("without columns, a row has as many items as fit, each as wide as its content") {
  // Each takes 28, and the gaps 2: five need 148, and the ring 8.
  Grid fits({.items = Items(5), .gap = 2, .show_names = false}, 156);
  CHECK(fits.Area(4) == Rect{.x = 128, .y = 8, .width = 20, .height = 20});
  Grid wraps({.items = Items(5), .gap = 2, .show_names = false}, 155);
  CHECK(wraps.Area(3).y == 8);
  CHECK(wraps.Area(4) == Rect{.x = 8, .y = 38, .width = 20, .height = 20});
  // One that is too wide for any row still has one of its own.
  Grid narrow({.items = Items(2), .show_names = false}, 30);
  CHECK(narrow.Area(1).y == 36);
}

TEST_CASE("a grid in a row that is short of room keeps what its items need") {
  Probed around(ChoiceGrid({.items = Items(4), .columns = 2, .gap = 4, .show_names = false}));
  const Probe* probe = around.probe;
  TestWindow window(
    Row({}, std::move(around.element), Box({.width = 100, .height = 10}, Column({}))));
  window.Paint(120, 200);
  CHECK(probe->bounds().width == (2 * 28) + 4 + 8);
}

TEST_CASE("the names are below the contents, and only that of the chosen one is not pale") {
  Grid grid({.items = Items(2), .selected = Signal(1), .columns = 2});
  const std::vector<GlyphRun> runs = Runs(grid.Paint());
  REQUIRE(runs.size() == 2);
  CHECK(runs[0].color == kLightTheme.secondary_text);
  CHECK(runs[1].color == kLightTheme.text);
  CHECK(runs[0].font != runs[1].font);
}

TEST_CASE(
  "a click chooses an item, which has a line around it, and so has the one under the pointer") {
  Grid grid({.items = Items(4), .columns = 2, .show_names = false});
  CHECK(grid.Lines().empty());
  grid.Click(3);
  CHECK(grid.selected.Peek() == 3);
  CHECK(grid.Lines() == std::vector{kLightTheme.ring});
  const Rect other = grid.Area(0);
  Send(grid.window, PointerAction::kMove, other.x, other.y);
  CHECK(grid.Lines() == std::vector{kLightTheme.field_border, kLightTheme.ring});
  Press(grid.window, other.x, other.y);
  CHECK(grid.Lines() == std::vector{kLightTheme.secondary_text, kLightTheme.ring});
  const Rect beside = grid.Area(1);
  Release(grid.window, beside.x, beside.y);
  CHECK(grid.selected.Peek() == 3);
}

TEST_CASE("the keys choose the item beside, above and below, up to the ends") {
  Grid grid({.items = Items(5), .selected = Signal(0), .columns = 3, .show_names = false});
  grid.Focus();
  CHECK(grid.Lines() == std::vector(2, kLightTheme.ring));  // That of the focus too.
  CHECK(grid.After(Key::kUp) == 0);
  CHECK(grid.After(Key::kRight) == 1);
  CHECK(grid.After(Key::kDown) == 4);
  CHECK(grid.After(Key::kDown) == 4);
  CHECK(grid.After(Key::kUp) == 1);
  CHECK(grid.After(Key::kRight) == 2);
  CHECK(grid.After(Key::kDown) == 4);  // The nearest, as nothing is right below.
  CHECK(grid.After(Key::kLeft) == 3);
  CHECK(grid.After(Key::kHome) == 0);
  CHECK(grid.After(Key::kEnd) == 4);
  grid.selected.set(-1);
  CHECK(grid.After(Key::kDown) == 0);
  grid.selected.set(-1);
  CHECK(grid.After(Key::kUp) == 0);
  grid.selected.set(9);
  CHECK(grid.After(Key::kUp) == 4);
}

TEST_CASE("Up and Down go row by row, also where the rows have different numbers of items") {
  Grid grid({.items = Items(9), .selected = Signal(8), .show_names = false}, 100);
  grid.Focus();
  CHECK(grid.After(Key::kUp) == 5);
  CHECK(grid.After(Key::kUp) == 2);
  CHECK(grid.After(Key::kDown) == 5);
}

TEST_CASE("the keys scroll the chosen item into view") {
  const Signal<int> selected(0);
  TestWindow window(Scroll(
    ChoiceGrid({.items = Items(10), .selected = selected, .columns = 1, .show_names = false})));
  window.Paint(100, 60);
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  window.Paint(100, 60);
  Down(window, Key::kEnd);
  window.Paint(100, 60);
  const std::vector<Rect> last = Filled(window.Paint(100, 60), ColorAt(9));
  REQUIRE(last.size() == 1);
  CHECK(last[0].y >= 0);
  CHECK(last[0].y + last[0].height <= 60);
}

TEST_CASE("a disabled grid ignores input, and its names are grey") {
  Grid grid({.items = Items(2), .selected = Signal(0), .columns = 2, .disabled = true});
  grid.Click(1);
  grid.Focus();
  CHECK(grid.After(Key::kRight) == 0);
  CHECK(grid.After(Key::kDown) == 0);
  for (const GlyphRun& run : Runs(grid.Paint())) {
    CHECK(run.color == kLightTheme.disabled_text);
  }
}

TEST_CASE("a grid without items takes no input") {
  Grid grid({.columns = 3});
  grid.Focus();
  CHECK(grid.After(Key::kDown) == -1);
  CHECK(grid.After(Key::kRight) == -1);
}

TEST_CASE("a grid builds each content once, and what that reads is not followed") {
  const Signal<int> read(0);
  int built = 0;
  std::optional<Element> element;
  const Effect effect([&] {
    element = ChoiceGrid({.items = {{.name = "a", .content = [&] {
                                       ++built;
                                       static_cast<void>(read.get());
                                       return Text("a");
                                     }}}});
  });
  read.set(1);
  CHECK(built == 1);
}

TEST_CASE("after a scroll, the item that came under a resting pointer is marked") {
  const Signal<int> selected(-1);
  TestWindow window(Scroll(
    ChoiceGrid({.items = Items(10), .selected = selected, .columns = 1, .show_names = false})));
  const auto marked = [&window] {
    std::vector<float> at;
    const Frame frame = window.Paint();
    for (const FrameItem& item : frame.items) {
      if (const auto* rect = std::get_if<RoundedRect>(&item);
          rect != nullptr && rect->border_width > 0) {
        at.push_back(rect->rect.y);  // NOLINT(performance-inefficient-vector-operation)
      }
    }
    return at;
  };
  window.Paint();
  Send(window, PointerAction::kMove, 20, 20);
  const std::vector<float> first = marked();
  REQUIRE(first.size() == 1);
  // By two items of 28.
  window.root.OnScroll({.position = {.x = 20, .y = 20}, .delta = {.y = 56}});
  CHECK(marked() == first);  // The third one, where the first one was.
}

TEST_CASE("an item without a content shows nothing, and is chosen like the others") {
  const Signal<int> selected(-1);
  Grid grid({.items = {{.name = "none"}}, .selected = selected});
  Press(grid.window, 6, 6);
  Release(grid.window, 6, 6);
  CHECK(selected.Peek() == 0);
}

}  // namespace
}  // namespace mimikit
