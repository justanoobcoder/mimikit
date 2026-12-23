#include <string>
#include <utility>
#include <variant>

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

}  // namespace
}  // namespace mimikit
