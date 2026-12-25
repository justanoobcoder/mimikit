// Split, and the SidePanel that the user resizes.

#include <chrono>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <utility>

#include <doctest/doctest.h>

#include "core/accessibility.hpp"
#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/widget.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// A Split of 200 by 100 with a panel of 80, whose line is at the left end of 80.
struct Halves {
  explicit Halves(PanelSide side = PanelSide::kLeft, bool side_panel = false)
      : window(Make(side, side_panel)) {
    window.root.OnFocusChange(true);
    window.Paint();
  }

  Element Make(PanelSide side, bool side_panel) {
    if (side_panel) {
      return SidePanel(
        {.pinned = pinned,
         .side = side,
         .resize =
           PanelResize{.size = size, .min = 40, .max = 120, .min_content = 60, .initial = 70}},
        std::move(panel.element), std::move(content.element));
    }
    return Split(
      {.side = side, .size = size, .min = 40, .max = 120, .min_content = 60, .initial = 70},
      Show(panel_shown, std::move(panel.element)), Show(content_shown, std::move(content.element)));
  }

  // Drags the line from `from` to `to`.
  void Drag(float from, float to) {
    Press(window, from, 50);
    Send(window, PointerAction::kMove, to, 50);
    window.Paint();
  }

  const Signal<float> size{80};
  const Signal<bool> pinned{true};
  const Signal<bool> panel_shown{true};
  const Signal<bool> content_shown{true};
  Probed panel{10, 10};
  Probed content{10, 10};
  TestWindow window;
};

TEST_CASE("a Split gives the panel its size and the content the rest") {
  SUBCASE("at the left") {
    const Halves halves;
    CHECK(halves.panel.probe->bounds() == Rect{0, 0, 80, 100});
    CHECK(halves.content.probe->bounds() == Rect{81, 0, 119, 100});
  }
  SUBCASE("at the right") {
    const Halves halves(PanelSide::kRight);
    CHECK(halves.panel.probe->bounds() == Rect{120, 0, 80, 100});
    CHECK(halves.content.probe->bounds() == Rect{0, 0, 119, 100});
  }
  SUBCASE("at the bottom, where the content needs its least height") {
    const Halves halves(PanelSide::kBottom);
    CHECK(halves.panel.probe->bounds() == Rect{0, 60, 200, 40});
    CHECK(halves.content.probe->bounds() == Rect{0, 0, 200, 59});
  }
  SUBCASE("a SidePanel") {
    const Halves halves(PanelSide::kLeft, true);
    CHECK(halves.panel.probe->bounds() == Rect{0, 0, 80, 100});
    CHECK(halves.content.probe->bounds() == Rect{81, 0, 119, 100});
  }
}

TEST_CASE("the line of a Split is dragged within the limits") {
  bool side_panel = false;
  SUBCASE("a Split") {}
  SUBCASE("a SidePanel") { side_panel = true; }
  Halves halves(PanelSide::kLeft, side_panel);
  // From a bit beside it.
  halves.Drag(83, 93);
  CHECK(halves.size.Peek() == 90);
  CHECK(halves.panel.probe->bounds().width == 90);
  CHECK(halves.window.host.cursors.back() == CursorShape::kResizeHorizontal);
  // Past the limits the panel waits for the pointer to come back.
  Send(halves.window, PointerAction::kMove, 190, 50);
  CHECK(halves.size.Peek() == 120);
  Send(halves.window, PointerAction::kMove, 0, 50);
  CHECK(halves.size.Peek() == 40);
  Send(halves.window, PointerAction::kMove, 73, 50);
  CHECK(halves.size.Peek() == 70);
  Release(halves.window, 73, 50);
  Send(halves.window, PointerAction::kMove, 100, 50);
  CHECK(halves.size.Peek() == 70);
}

TEST_CASE("a panel at the end grows as its line goes to the start") {
  Halves halves(PanelSide::kRight);
  halves.Drag(119, 109);
  CHECK(halves.size.Peek() == 90);
}

TEST_CASE("a small window makes a panel smaller, but not what the user chose") {
  Halves halves;
  halves.window.Paint(120);
  CHECK(halves.panel.probe->bounds().width == 59);
  CHECK(halves.size.Peek() == 80);
  // Below the least width of the content too.
  halves.window.Paint(80);
  CHECK(halves.panel.probe->bounds().width == 40);
  CHECK(halves.content.probe->bounds().width == 39);
  halves.window.Paint(20);
  CHECK(halves.panel.probe->bounds().width == 19);
  CHECK(halves.content.probe->bounds().width == 0);
  Down(halves.window, Key::kTab);
  Down(halves.window, Key::kRight);
  CHECK(halves.size.Peek() == 80);
  // A key that cannot make it larger changes nothing either.
  halves.window.Paint(120);
  Down(halves.window, Key::kRight);
  CHECK(halves.size.Peek() == 80);
  halves.window.Paint(200);
  CHECK(halves.panel.probe->bounds().width == 80);
}

TEST_CASE("the keys move the line of a Split") {
  Halves halves;
  Down(halves.window, Key::kTab);
  Down(halves.window, Key::kRight);
  CHECK(halves.size.Peek() == 90);
  // Before the next layout.
  Down(halves.window, Key::kRight);
  CHECK(halves.size.Peek() == 100);
  Down(halves.window, Key::kLeft);
  CHECK(halves.size.Peek() == 90);
  Down(halves.window, Key::kUp);
  CHECK(halves.size.Peek() == 90);
  Down(halves.window, Key::kHome);
  CHECK(halves.size.Peek() == 40);
  Down(halves.window, Key::kEnd);
  CHECK(halves.size.Peek() == 120);
  Down(halves.window, Key::kEnter);
  CHECK(halves.size.Peek() == 70);
}

TEST_CASE("a double click on the line sets the initial size") {
  Halves halves;
  halves.window.root.OnPointer({.action = PointerAction::kPress,
                                .position = {80, 50},
                                .button = PointerButton::kPrimary,
                                .clicks = 2});
  Send(halves.window, PointerAction::kMove, 90, 50);
  CHECK(halves.size.Peek() == 70);
}

TEST_CASE("a hidden part of a Split leaves all the room to the other one") {
  Halves halves;
  Down(halves.window, Key::kTab);
  halves.panel_shown.set(false);
  halves.window.Paint();
  CHECK(halves.content.probe->bounds() == Rect{0, 0, 200, 100});
  // The line is gone, also for the keys.
  Down(halves.window, Key::kRight);
  CHECK(halves.size.Peek() == 80);
  halves.Drag(80, 100);
  CHECK(halves.size.Peek() == 80);
  Release(halves.window, 100, 50);
  halves.content_shown.set(false);
  halves.window.Paint();
  halves.panel_shown.set(true);
  halves.window.Paint();
  CHECK(halves.panel.probe->bounds() == Rect{0, 0, 200, 100});
  halves.content_shown.set(true);
  halves.window.Paint();
  CHECK(halves.panel.probe->bounds() == Rect{0, 0, 80, 100});
}

TEST_CASE("of nested Splits the inner panel gives way first") {
  const Signal<float> outer{60};
  const Signal<float> inner{70};
  Probed sidebar;
  Probed list;
  Probed reader;
  TestWindow window(Split({.size = outer, .min = 30, .min_content = 40 + 1 + 50},
                          std::move(sidebar.element),
                          Split({.size = inner, .min = 40, .min_content = 50},
                                std::move(list.element), std::move(reader.element))));
  window.Paint(200);
  CHECK(sidebar.probe->bounds().width == 60);
  CHECK(list.probe->bounds().width == 70);
  window.Paint(162);
  CHECK(sidebar.probe->bounds().width == 60);
  CHECK(list.probe->bounds().width == 50);
  window.Paint(142);
  CHECK(sidebar.probe->bounds().width == 50);
  CHECK(list.probe->bounds().width == 40);
  CHECK(reader.probe->bounds().width == 50);
}

TEST_CASE("the line of a SidePanel that hides cannot be dragged") {
  Halves halves(PanelSide::kLeft, true);
  halves.pinned.set(false);
  halves.window.Paint();
  halves.window.host.now += std::chrono::seconds(1);
  halves.window.Paint();
  CHECK(halves.content.probe->bounds() == Rect{0, 0, 200, 100});
  halves.Drag(80, 100);
  CHECK(halves.size.Peek() == 80);
}

TEST_CASE("a press on the line of a Split leaves the focus where it is") {
  const Signal<float> size{80};
  const FocusHandle field;
  TestWindow window(Split({.size = size}, Text("a"),
                          TextField({.value = Signal<std::string>(""), .focus = field})));
  window.root.OnFocusChange(true);
  window.Paint();
  field.Focus();
  window.Paint();
  Press(window, 80, 5);
  Release(window, 80, 5);
  CHECK(field.focused());
}

TEST_CASE("a panel that hides while its line is dragged is not resized any more") {
  Halves halves;
  halves.Drag(80, 90);
  CHECK(halves.size.Peek() == 90);
  halves.panel_shown.set(false);
  halves.window.Paint();
  Send(halves.window, PointerAction::kMove, 110, 50);
  CHECK(halves.size.Peek() == 90);
}

TEST_CASE("the line of a Split leaves the scrollbar before it alone") {
  Halves halves;
  halves.Drag(77, 97);
  CHECK(halves.size.Peek() == 80);
  Release(halves.window, 97, 50);
  halves.Drag(86, 96);
  CHECK(halves.size.Peek() == 90);
}

TEST_CASE("a Split without a limit has its least width for an infinite size") {
  const Signal<float> size{std::numeric_limits<float>::infinity()};
  Probed panel;
  TestWindow window(Row({}, Split({.size = size, .min = 40}, std::move(panel.element), Text("b"))));
  window.Paint(200);
  CHECK(std::isfinite(panel.probe->bounds().width));
}

}  // namespace
}  // namespace mimikit
