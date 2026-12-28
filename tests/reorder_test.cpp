// Reorderable and DragHandle.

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

#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

using Names = std::vector<std::string>;
using Moves = std::vector<std::pair<std::size_t, std::size_t>>;

constexpr std::chrono::milliseconds kLong{1000};  // Longer than any animation.
constexpr float kRowHeight = 20;

// Rows of 200 by 20 with a handle of 20 by 20 at the left, below each other from the top of the
// window. Each fills its place with a color of its own. The list is in what `around` makes.
struct ListWindow {
  explicit ListWindow(
    Names list, ReorderOptions options = {}, bool obeys = true,
    const std::function<Element(Element)>& around =
      [](Element rows) { return Column({}, std::move(rows)); })
      : names(std::move(list)), window(around(MakeList(std::move(options), obeys))) {
    window.Paint();
    window.root.OnFocusChange(true);
  }

  Element MakeList(ReorderOptions options, bool obeys) {
    options.on_move = [this, obeys](std::size_t from, std::size_t to) {
      moves.emplace_back(from, to);
      if (obeys) {
        Names list = names.Peek();
        MoveItem(list, from, to);
        names.set(std::move(list));
      }
    };
    return Reorderable(
      names, [](const std::string& name) { return name; },
      [this](const Signal<std::string>& name) {
        ++built;
        return Box({.fill = ColorOf(name.Peek()), .height = kRowHeight},
                   Row({}, DragHandle(Box({.width = 20, .height = kRowHeight}, Text("=")))));
      },
      std::move(options));
  }

  static Color ColorOf(const std::string& name) {
    return {.red = static_cast<float>(name[0] - 'a') / 8, .green = 0.25F, .blue = 0.75F};
  }

  // Whether the row is painted between the start and the end of a group.
  static bool InGroup(const Frame& frame, const std::string& name) {
    bool inside = false;
    for (const FrameItem& item : frame.items) {
      const auto* rect = std::get_if<RoundedRect>(&item);
      if (rect != nullptr && rect->fill == ColorOf(name)) {
        return inside;
      }
      inside = std::holds_alternative<GroupStart>(item) ||
               (inside && !std::holds_alternative<GroupEnd>(item));
    }
    FAIL("no row " << name);
    return false;
  }
  // Where the row is painted now.
  Point At(const std::string& name) {
    const Frame frame = window.Paint();
    for (const FrameItem& item : frame.items) {
      const auto* rect = std::get_if<RoundedRect>(&item);
      if (rect != nullptr && rect->fill == ColorOf(name)) {
        return {.x = rect->rect.x, .y = rect->rect.y};
      }
    }
    FAIL("no row " << name);
    return {};
  }
  // The same once nothing moves.
  Point AtRest(const std::string& name) {
    window.Paint();
    window.host.now += kLong;
    return At(name);
  }
  // Paints frames for two seconds.
  void Wait() {
    for (int i = 0; i < 125; ++i) {
      window.Paint();
      window.host.now += std::chrono::milliseconds(16);
    }
  }
  void Drag(float x, float y) { Send(window, PointerAction::kMove, x, y); }

  Signal<Names> names;
  Moves moves;
  int built = 0;
  TestWindow window;
};

bool HasShadow(const Frame& frame) {
  return std::ranges::any_of(frame.items, [](const FrameItem& item) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    return rect != nullptr && rect->blur > 0 && rect->fill.alpha > 0;
  });
}

TEST_CASE("MoveItem puts an item at the place it is given") {
  const auto moved = [](std::size_t from, std::size_t to) {
    Names list{"a", "b", "c", "d"};
    MoveItem(list, from, to);
    return list;
  };
  CHECK(moved(0, 2) == Names{"b", "c", "a", "d"});
  CHECK(moved(0, 3) == Names{"b", "c", "d", "a"});
  CHECK(moved(3, 1) == Names{"a", "d", "b", "c"});
  CHECK(moved(1, 1) == Names{"a", "b", "c", "d"});
}

TEST_CASE("a dragged row follows the pointer, and those it passes slide to make room") {
  ListWindow list({"a", "b", "c"});
  Press(list.window, 10, 10);
  list.Drag(40, 35);
  CHECK(list.At("a") == Point{30, 25});
  CHECK(list.At("b") == Point{0, 20});  // On its way from here.
  list.window.host.now += std::chrono::milliseconds(40);
  const float between = list.At("b").y;
  CHECK(between < 20);
  CHECK(between > 0);
  CHECK(list.AtRest("b") == Point{0, 0});
  CHECK(list.AtRest("c") == Point{0, 40});
  // Back again.
  list.Drag(10, 12);
  CHECK(list.AtRest("b") == Point{0, 20});
  CHECK(list.moves.empty());
}

TEST_CASE("dropping a row tells the app, and all rows slide on from where they were") {
  ListWindow list({"a", "b", "c"});
  Press(list.window, 10, 10);
  list.Drag(40, 90);
  CHECK(list.AtRest("c") == Point{0, 20});
  Release(list.window, 40, 90);
  CHECK(list.moves == Moves{{0, 2}});
  CHECK(list.names.Peek() == Names{"b", "c", "a"});
  CHECK(list.built == 3);
  CHECK(list.At("a") == Point{30, 80});
  CHECK(list.At("b") == Point{0, 0});
  CHECK(list.At("c") == Point{0, 20});
  CHECK(list.AtRest("a") == Point{0, 40});
  CHECK_FALSE(HasShadow(list.window.Paint()));
}

TEST_CASE("a row can be dragged up") {
  ListWindow list({"a", "b", "c"});
  Press(list.window, 10, 50);
  list.Drag(10, 25);
  CHECK(list.AtRest("a") == Point{0, 0});
  CHECK(list.AtRest("b") == Point{0, 40});
  Release(list.window, 10, 25);
  CHECK(list.moves == Moves{{2, 1}});
}

TEST_CASE("rows go back if the app does not move them") {
  ListWindow list({"a", "b"}, {}, false);
  Press(list.window, 10, 10);
  list.Drag(10, 35);
  CHECK(list.AtRest("b") == Point{0, 0});
  Release(list.window, 10, 35);
  CHECK(list.moves == Moves{{0, 1}});
  CHECK(list.AtRest("a") == Point{0, 0});
  CHECK(list.AtRest("b") == Point{0, 20});
}

TEST_CASE("a row dropped in its own place, or hardly dragged, is not moved") {
  ListWindow list({"a", "b"});
  Press(list.window, 10, 10);
  list.Drag(11, 11);
  CHECK(list.At("a") == Point{0, 0});
  CHECK_FALSE(HasShadow(list.window.Paint()));
  list.Drag(100, 15);
  CHECK(list.At("a") == Point{90, 5});
  Release(list.window, 100, 15);
  CHECK(list.AtRest("a") == Point{0, 0});
  CHECK(list.moves.empty());
}

TEST_CASE("Escape, the pointer leaving and a change of the list end a drag without a move") {
  ListWindow list({"a", "b", "c"});
  Press(list.window, 10, 10);
  list.Drag(10, 60);
  SUBCASE("Escape") { Down(list.window, Key::kEscape); }
  SUBCASE("leaving") { Send(list.window, PointerAction::kLeave, 0, 0); }
  SUBCASE("a row that goes") { list.names.set({"a", "b"}); }
  SUBCASE("another order") { list.names.set({"a", "c", "b"}); }
  SUBCASE("the dragged row goes") { list.names.set({"b", "c", "a2"}); }
  const Names names = list.names.Peek();
  list.Drag(10, 70);
  Release(list.window, 10, 70);
  CHECK(list.moves.empty());
  CHECK(list.names.Peek() == names);
  if (names[0] == "a") {
    CHECK(list.AtRest("a") == Point{0, 0});
  }
  CHECK(list.AtRest("b") == Point{0, names[1] == "b" ? 20.0F : (names[0] == "b" ? 0.0F : 40.0F)});
}

TEST_CASE("Escape during a drag does not close the dialog around the list") {
  const Signal<bool> open{true};
  const Names names{"a", "b"};
  TestWindow window(Dialog({.open = open}, [names] {
    return Reorderable(
      names, [](const std::string& name) { return name; },
      [](const Signal<std::string>&) {
        return DragHandle(Box({.width = 20, .height = kRowHeight}, Text("=")));
      },
      {});
  }));
  window.root.OnFocusChange(true);
  window.Paint(400, 300);
  Press(window, 200, 145);
  Send(window, PointerAction::kMove, 200, 170);
  CHECK(HasShadow(window.Paint(400, 300)) == false);  // It fades in.
  window.host.now += kLong;
  CHECK(HasShadow(window.Paint(400, 300)));
  Down(window, Key::kEscape);
  CHECK(open.Peek());
  Down(window, Key::kEscape);
  CHECK_FALSE(open.Peek());
}

TEST_CASE("Alt with an arrow moves the row of the focused handle, which keeps the focus") {
  ListWindow list({"a", "b", "c"});
  Down(list.window, Key::kTab);
  Down(list.window, Key::kUp, {.alt = true});
  CHECK(list.moves.empty());
  Down(list.window, Key::kDown);
  CHECK(list.moves.empty());
  Down(list.window, Key::kDown, {.alt = true});
  CHECK(list.names.Peek() == Names{"b", "a", "c"});
  CHECK(list.At("a") == Point{0, 0});
  CHECK(list.AtRest("a") == Point{0, 20});
  Down(list.window, Key::kDown, {.alt = true});
  Down(list.window, Key::kDown, {.alt = true});
  CHECK(list.moves == Moves{{0, 1}, {1, 2}});
  CHECK(list.AtRest("a") == Point{0, 40});
}

TEST_CASE("rows slide when the app changes their order, but not when some come or go") {
  ListWindow list({"a", "b", "c"});
  list.names.set({"c", "a", "b"});
  CHECK(list.At("c") == Point{0, 40});
  CHECK(list.At("a") == Point{0, 0});
  CHECK(list.AtRest("c") == Point{0, 0});
  list.names.set({"a", "b"});
  CHECK(list.At("a") == Point{0, 0});
  list.names.set({"d", "a", "b"});
  CHECK(list.At("a") == Point{0, 20});
}

TEST_CASE("nothing is drawn again once the rows stand still, also during a drag") {
  ListWindow list({"a", "b", "c"});
  Press(list.window, 10, 10);
  list.Drag(10, 40);
  list.AtRest("a");
  list.window.host.invalidations = 0;
  list.window.Paint();
  CHECK(list.window.host.invalidations == 0);
  Release(list.window, 10, 40);
  list.AtRest("a");
  list.window.host.invalidations = 0;
  list.window.Paint();
  CHECK(list.window.host.invalidations == 0);
}

TEST_CASE("the gap and the lines between the rows keep their place during a drag") {
  ListWindow list({"a", "b", "c"}, {.gap = 4, .separators = true});
  const auto lines = [&list] {
    std::vector<float> tops;
    const Frame frame = list.window.Paint();
    for (const FrameItem& item : frame.items) {
      const auto* rect = std::get_if<RoundedRect>(&item);
      if (rect != nullptr && rect->rect.height == 1) {
        tops.push_back(rect->rect.y);
      }
    }
    return tops;
  };
  CHECK(list.At("b") == Point{0, 25});
  CHECK(lines() == std::vector<float>{22, 47});
  Press(list.window, 10, 10);
  list.Drag(10, 90);
  CHECK(lines() == std::vector<float>{22, 47});
  CHECK(list.AtRest("c") == Point{0, 25});
}

TEST_CASE("rows of different heights make room for the one that is dragged") {
  const Signal<Names> names({"short", "tall"});
  Moves moves;
  TestWindow window(Column(
    {}, Reorderable(
          names, [](const std::string& name) { return name; },
          [](const Signal<std::string>& name) {
            const float height = name.Peek() == "tall" ? 60 : 20;
            return Box({.fill = height == 60 ? kRed : Color{.blue = 1}, .height = height},
                       Row({}, DragHandle(Box({.width = 20, .height = 20}, Text("=")))));
          },
          {.on_move = [&moves](std::size_t from, std::size_t to) { moves.emplace_back(from, to); },
           .separators = true})));
  window.Paint();
  Press(window, 10, 10);
  Send(window, PointerAction::kMove, 10, 39);  // Its end is before the middle of the tall one.
  Send(window, PointerAction::kMove, 10, 42);
  window.Paint();
  window.host.now += kLong;
  const Frame frame = window.Paint();
  const auto rect = [&frame](auto matches) {
    for (const FrameItem& item : frame.items) {
      const auto* shown = std::get_if<RoundedRect>(&item);
      if (shown != nullptr && matches(*shown)) {
        return shown->rect;
      }
    }
    return Rect{};
  };
  CHECK(rect([](const RoundedRect& shown) { return shown.fill == kRed; }).y == 0);
  CHECK(rect([](const RoundedRect& shown) { return shown.rect.height == 1; }).y == 60);
  Release(window, 10, 42);
  CHECK(moves == Moves{{0, 1}});
}

TEST_CASE("a dragged row is drawn over what follows the list, outside of the Scroll around it") {
  const Signal<Names> names({"a", "b", "c", "d"});
  TestWindow window(Column(
    {},
    Box({.height = 50}, Scroll(Reorderable(
                          names, [](const std::string& name) { return name; },
                          [](const Signal<std::string>& name) {
                            return Box(
                              {.fill = ListWindow::ColorOf(name.Peek()), .height = kRowHeight},
                              Row({}, DragHandle(Box({.width = 20, .height = 20}, Text("=")))));
                          },
                          {}))),
    Box({.fill = kRed, .height = 40}, Text("below"))));
  const auto find = [](const Frame& frame, Color fill) -> std::pair<std::size_t, Rect> {
    for (std::size_t i = 0; i < frame.items.size(); ++i) {
      const auto* rect = std::get_if<RoundedRect>(&frame.items[i]);
      if (rect != nullptr && rect->fill == fill) {
        return {i, rect->rect};
      }
    }
    return {0, {}};
  };
  window.Paint();
  window.root.OnScroll({.position = {.x = 10, .y = 10}, .delta = {.y = 10}});
  window.Paint();
  Press(window, 10, 20);  // The row "b", which is shown from 10 to 30.
  Send(window, PointerAction::kMove, 10, 70);
  const Frame frame = window.Paint();
  const auto [row, place] = find(frame, ListWindow::ColorOf("b"));
  CHECK(row > find(frame, kRed).first);
  CHECK(place.y == 60);
  // No clip is left on it.
  std::optional<Rect> clip;
  for (std::size_t i = 0; i < row; ++i) {
    if (const auto* set = std::get_if<SetClip>(&frame.items[i])) {
      clip = set->rect;
    }
  }
  CHECK((!clip || clip->height == 100));
  // Scrolling under the still pointer leaves the row there.
  window.root.OnScroll({.position = {.x = 10, .y = 10}, .delta = {.y = 15}});
  CHECK(find(window.Paint(), ListWindow::ColorOf("b")).second.y == 60);
}

// 160 high, in a window of 100.
const Names kLongList{"a", "b", "c", "d", "e", "f", "g", "h"};

TEST_CASE("a row held at the edge of a Scroll scrolls the list to its end, and no further") {
  std::function<Element(Element)> around;
  SUBCASE("alone") {
    around = [](Element rows) { return Scroll(std::move(rows)); };
  }
  SUBCASE("before something else") {
    around = [](Element rows) {
      return Scroll(Column({}, std::move(rows), Box({.height = 300}, Column({}))));
    };
  }
  SUBCASE("in a Scroll that is itself partly out of view") {
    around = [](Element rows) {
      return Scroll(Column({}, Box({.height = 120}, Scroll(std::move(rows))),
                           Box({.height = 300}, Column({}))));
    };
  }
  ListWindow list(kLongList, {}, true, around);
  Press(list.window, 10, 10);
  list.Drag(10, 99);
  list.Wait();
  CHECK(list.At("a") == Point{0, 89});
  CHECK(list.At("h").y == doctest::Approx(60));
  // Nothing is left to do for a still pointer.
  list.window.host.invalidations = 0;
  list.window.Paint();
  CHECK(list.window.host.invalidations == 0);
  // Back up, with the pointer above the window.
  list.Drag(10, -30);
  list.Wait();
  CHECK(list.At("b").y == doctest::Approx(20));
  list.Drag(10, 99);
  list.Wait();
  Release(list.window, 10, 99);
  CHECK(list.moves == Moves{{0, 7}});
}

TEST_CASE("a Scroll stands still unless a row is held at its edge") {
  ListWindow list(kLongList, {}, true, [](Element rows) { return Scroll(std::move(rows)); });
  Press(list.window, 10, 10);
  SUBCASE("away from it") { list.Drag(10, 60); }
  SUBCASE("at the edge where the list ends") { list.Drag(10, 0); }
  SUBCASE("after Escape") {
    list.Drag(10, 99);
    Down(list.window, Key::kEscape);
  }
  SUBCASE("after a change of the rows") {
    list.Drag(10, 99);
    list.names.set({"a", "b", "c", "e", "d", "f", "g", "h"});
  }
  SUBCASE("after a drop") {
    list.Drag(10, 99);
    Release(list.window, 10, 99);
    list.names.set(kLongList);
  }
  list.Wait();
  Down(list.window, Key::kEscape);
  CHECK(list.AtRest("a") == Point{0, 0});
}

TEST_CASE("a Scroll moves by time, slower further from its edge, and does not jump after a pause") {
  // Returns how far it scrolls in `pause` with the pointer at `y`.
  const auto scrolled = [](float y, std::chrono::milliseconds pause) {
    ListWindow list(kLongList, {}, true, [](Element rows) { return Scroll(std::move(rows)); });
    Press(list.window, 10, 30);
    list.Drag(10, y);
    list.window.Paint();
    list.window.host.now += pause;
    list.window.Paint();
    Down(list.window, Key::kEscape);
    return 60 - list.AtRest("d").y;
  };
  const float near = scrolled(100, std::chrono::milliseconds(10));
  CHECK(near > 0);
  CHECK(scrolled(100, std::chrono::milliseconds(20)) == doctest::Approx(2 * near));
  CHECK(scrolled(80, std::chrono::milliseconds(10)) < near / 2);
  CHECK(scrolled(80, std::chrono::minutes(1)) < 10);
}

TEST_CASE("a pointer that is hardly in the zone at the edge still scrolls the list to its end") {
  ListWindow list(kLongList, {}, true, [](Element rows) { return Scroll(std::move(rows)); });
  list.window.root.OnScroll({.position = {.x = 10, .y = 10}, .delta = {.y = 20}});
  list.window.Paint();
  Press(list.window, 10, 10);  // The row "b", 10 from its top.
  list.Drag(10, 75.00390625F);
  list.Wait();
  list.window.host.invalidations = 0;
  list.window.Paint();
  CHECK(list.window.host.invalidations == 0);
  Down(list.window, Key::kEscape);
  CHECK(list.AtRest("h").y == doctest::Approx(80));
}

TEST_CASE("a drag does not start among rows that have no place yet") {
  ListWindow list({"a", "b"});
  Press(list.window, 10, 30);
  list.names.set({"a", "b", "c"});
  list.Drag(10, 35);
  Release(list.window, 10, 35);
  CHECK(list.moves.empty());
}

TEST_CASE("a dragged row goes back from where it is when another one goes") {
  ListWindow list({"a", "b", "c"});
  Press(list.window, 10, 50);
  list.Drag(10, 20);
  CHECK(list.At("c") == Point{0, 10});
  list.names.set({"b", "c"});
  CHECK(list.At("c") == Point{0, 10});
  CHECK(list.AtRest("c") == Point{0, 20});
}

TEST_CASE("a drag ends when the handle loses the focus, with which it would lose Escape") {
  ListWindow list({"a", "b"});
  Press(list.window, 10, 10);
  list.Drag(10, 40);
  Down(list.window, Key::kTab);
  Release(list.window, 10, 40);
  CHECK(list.moves.empty());
  CHECK(list.AtRest("a") == Point{0, 0});
}

TEST_CASE("a key lifts a row only if the app moves it") {
  for (const bool obeys : {false, true}) {
    CAPTURE(obeys);
    ListWindow list({"a", "b"}, {}, obeys);
    Down(list.window, Key::kTab);
    Down(list.window, Key::kDown, {.alt = true});
    CHECK(list.moves.size() == 1);
    CHECK(HasShadow(list.window.Paint()) == obeys);
  }
}

bool LooksPressed(const Frame& frame) {
  return std::ranges::any_of(frame.items, [](const FrameItem& item) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    return rect != nullptr && rect->fill == kLightTheme.button_pressed;
  });
}

TEST_CASE("a handle looks pressed until the drag ends, also one that the list has given up") {
  ListWindow list({"a", "b"});
  Press(list.window, 10, 10);
  list.Drag(100, 80);
  CHECK(LooksPressed(list.window.Paint()));
  list.names.set({"a", "b", "c"});
  list.AtRest("a");
  list.window.host.invalidations = 0;
  SUBCASE("by a release") { Release(list.window, 100, 80); }
  SUBCASE("by Escape") { Down(list.window, Key::kEscape); }
  CHECK(list.window.host.invalidations == 1);
  CHECK_FALSE(LooksPressed(list.window.Paint()));
}

TEST_CASE("lines between rows that are out of view are left out") {
  Names names;
  for (int i = 0; i < 1000; ++i) {
    names.push_back(std::to_string(i));
  }
  TestWindow window(Scroll(Reorderable(
    names, [](const std::string& name) { return name; },
    [](const Signal<std::string>&) { return Box({.height = kRowHeight}, Column({})); },
    {.separators = true})));
  CHECK(window.Paint().items.size() < 20);
}

TEST_CASE("a handle outside of a Reorderable does nothing") {
  TestWindow window(DragHandle(Text("=")));
  window.Paint();
  window.root.OnFocusChange(true);
  Press(window, 5, 5);
  Send(window, PointerAction::kMove, 50, 50);
  Release(window, 50, 50);
  Down(window, Key::kDown, {.alt = true});
  CHECK_FALSE(HasShadow(window.Paint()));
}

TEST_CASE("a lifted row fades with the list, and may shape text meanwhile") {
  const Signal<bool> shown{true};
  ListWindow list({"a", "b"}, {}, true,
                  [shown](Element rows) { return Column({}, Fade(shown, std::move(rows))); });
  Press(list.window, 10, 10);
  Send(list.window, PointerAction::kMove, 10, 22);
  list.window.host.now += std::chrono::milliseconds(50);
  list.window.Paint();
  shown.set(false);
  CHECK(list.window.Paint().items.size() > 2);  // Still opaque.
  list.window.host.now += std::chrono::milliseconds(50);
  const Frame frame = list.window.Paint();
  CHECK(ListWindow::InGroup(frame, "a"));
  CHECK(ListWindow::InGroup(frame, "b"));
}

TEST_CASE("a lifted row with an empty field is painted while it vanishes") {
  const Signal<bool> shown{true};
  const Signal<Names> names{Names{"a", "b"}};
  TestWindow window(Column(
    {}, Fade(shown, Reorderable(
                      names, [](const std::string& name) { return name; },
                      [](const Signal<std::string>&) {
                        return Row({}, DragHandle(Box({.width = 20, .height = 20}, Text("="))),
                                   TextField({.placeholder = "empty"}));
                      },
                      {}))));
  window.Paint();
  Press(window, 10, 10);
  Send(window, PointerAction::kMove, 10, 25);
  shown.set(false);
  for (int i = 0; i < 4; ++i) {
    window.Paint(200 - static_cast<float>(i));
    window.host.now += std::chrono::milliseconds(30);
  }
  CHECK(window.host.errors.empty());
}

}  // namespace
}  // namespace mimikit
