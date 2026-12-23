// The shape of the pointer over the widgets.

#include <cstddef>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

using enum CursorShape;

// Returns the shape with the pointer at a point of `window`, which was painted.
CursorShape ShapeAt(TestWindow& window, float x, float y) {
  Send(window, PointerAction::kMove, x, y);
  return window.host.cursors.empty() ? kDefault : window.host.cursors.back();
}

CursorShape ShapeOver(Element element) {
  TestWindow window(std::move(element));
  window.Paint();
  return ShapeAt(window, 5, 5);
}

TEST_CASE("the hand is shown over every widget that is clicked, unless it is disabled") {
  for (const bool disabled : {false, true}) {
    CAPTURE(disabled);
    const CursorShape shape = disabled ? kDefault : kPointer;
    CHECK(ShapeOver(Button({.label = "a", .disabled = disabled})) == shape);
    CHECK(ShapeOver(MenuButton({.label = "a", .disabled = disabled})) == shape);
    CHECK(ShapeOver(Checkbox({.label = "a", .disabled = disabled})) == shape);
    CHECK(ShapeOver(Switch({.label = "a", .disabled = disabled})) == shape);
    CHECK(ShapeOver(Slider({.disabled = disabled})) == shape);
    CHECK(ShapeOver(ShortcutField({.disabled = disabled})) == shape);
    CHECK(ShapeOver(Segmented({.items = {"a"}, .disabled = disabled})) == shape);
    CHECK(ShapeOver(Select({.items = std::vector<std::string>{"a"}, .disabled = disabled})) ==
          shape);
  }
  CHECK(ShapeOver(Text("a")) == kDefault);
  CHECK(ShapeOver(TextField({})) == kText);
}

TEST_CASE("a handle shows an open hand, and a closed one while it is held") {
  TestWindow window(DragHandle(Box({.width = 20, .height = 20}, Text("a"))));
  window.Paint();
  CHECK(ShapeAt(window, 5, 5) == CursorShape::kGrab);
  Press(window, 5, 5);
  CHECK(ShapeAt(window, 90, 90) == CursorShape::kGrabbing);
  Release(window, 5, 5);
  CHECK(ShapeAt(window, 6, 5) == CursorShape::kGrab);
}

TEST_CASE("a button that is disabled under a still pointer gives the hand up") {
  const Signal<bool> disabled{false};
  TestWindow window(Button({.label = "a", .disabled = disabled}));
  window.Paint();
  CHECK(ShapeAt(window, 5, 5) == kPointer);
  disabled.set(true);
  window.Paint();
  CHECK(window.host.cursors.back() == kDefault);
}

// In a window of 200 by 100, rows of 30.
Element Rows(int count, std::optional<Signal<std::optional<int>>> selected) {
  std::vector<int> items(static_cast<size_t>(count));
  std::iota(items.begin(), items.end(), 0);
  return ListView(
    std::move(items), [](int item) { return item; },
    [](const Signal<int>&) { return Box({.height = 30}, Text("row")); },
    {.selected = std::move(selected)});
}

TEST_CASE("the hand is shown over the rows of a list that can be selected") {
  const Signal<std::optional<int>> selected{std::nullopt};
  TestWindow window(Rows(2, selected));
  window.Paint();
  CHECK(ShapeAt(window, 5, 5) == kPointer);
  CHECK(ShapeAt(window, 5, 80) == kDefault);  // Below the last row.
  CHECK(ShapeOver(Rows(2, std::nullopt)) == kDefault);
}

TEST_CASE("the scrollbar of a list has no hand, also while it is dragged over the rows") {
  const Signal<std::optional<int>> selected{std::nullopt};
  TestWindow window(Rows(20, selected));
  window.Paint();
  CHECK(ShapeAt(window, 5, 5) == kPointer);
  CHECK(ShapeAt(window, 195, 5) == kDefault);
  Press(window, 195, 5);
  CHECK(ShapeAt(window, 5, 20) == kDefault);
  Release(window, 5, 20);
  CHECK(ShapeAt(window, 5, 20) == kPointer);
}

TEST_CASE("the hand is shown over the items of a menu that can be chosen") {
  TestWindow window(ContextMenu(Text("a"), [] {
    return std::vector<MenuItem>{{.label = "on"}, {.label = "off", .disabled = true}};
  }));
  window.Paint();
  Send(window, PointerAction::kPress, 5, 5, PointerButton::kSecondary);
  REQUIRE(window.host.popups.size() == 1);
  TestPopup& opened = window.host.popups.back();
  const Size size = opened.size;
  TestWindow popup(std::move(opened.content));
  popup.root.set_popup();
  popup.Paint(size.width, size.height);
  CHECK(ShapeAt(popup, size.width / 2, size.height / 4) == kPointer);
  CHECK(ShapeAt(popup, size.width / 2, size.height * 3 / 4) == kDefault);
}

}  // namespace
}  // namespace mimikit
