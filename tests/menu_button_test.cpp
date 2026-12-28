#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "scene/frame.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// A window with a MenuButton at the top left.
struct Fixture {
  Fixture()
      : window(Column({.align = Align::kStart}, If(shown, [this] {
                        return MenuButton({.label = "File",
                                           .items =
                                             [this] {
                                               ++asked;
                                               return items;
                                             },
                                           .disabled = disabled});
                      }))) {
    window.root.OnFocusChange(true);
    window.Paint();
  }

  // Shows the menu that was asked for last.
  TestWindow& Popup() {
    REQUIRE_FALSE(window.host.popups.empty());
    popup.emplace(std::move(window.host.popups.back().content));
    popup->root.set_popup();
    popup->root.OnFocusChange(true);
    const Size size = window.host.popups.back().size;
    popup->Paint(size.width, size.height);
    return *popup;
  }
  void Click() {
    Send(window, PointerAction::kMove, 10, 10);
    Press(window, 10, 10);
    Release(window, 10, 10);
  }
  void Key(mimikit::Key key, bool pressed) { window.root.OnKey({.key = key, .pressed = pressed}); }
  // The fill of the button in the next frame.
  Color Fill() {
    const Frame frame = window.Paint();
    for (const FrameItem& item : frame.items) {
      if (const auto* rect = std::get_if<RoundedRect>(&item)) {
        return rect->fill;
      }
    }
    FAIL("no button");
    return {};
  }
  std::size_t opened() const { return window.host.popups.size(); }

  Signal<bool> shown{true};
  Signal<bool> disabled{false};
  int asked = 0;
  std::vector<std::string> chosen;
  std::vector<MenuItem> items{
    {.label = "Open", .on_click = [this] { chosen.emplace_back("Open"); }}};
  TestWindow window;
  std::optional<TestWindow> popup;
};

TEST_CASE("a menu button is a button with room for an arrow") {
  Fixture f;
  TestWindow button(Column({.align = Align::kStart}, Button({.label = "File"})));
  const Frame plain = button.Paint();
  const Frame with_arrow = f.window.Paint();
  const auto width = [](const Frame& frame) {
    return std::get<RoundedRect>(frame.items.front()).rect.width;
  };
  CHECK(width(with_arrow) ==
        doctest::Approx(width(plain) + style::kArrowGap + (2 * style::kArrowSize)).epsilon(0.02));
  int strokes = 0;
  for (const FrameItem& item : with_arrow.items) {
    strokes += std::holds_alternative<Stroke>(item) ? 1 : 0;
  }
  CHECK(strokes == 2);
}

TEST_CASE("a menu button without an arrow is as large as a button, also with only an icon") {
  const ImageSource dots = ImageSource::Bytes("<svg/>");
  const auto fill = [](Element element) {
    TestWindow window(Column({.align = Align::kStart}, std::move(element)));
    const Frame frame = window.Paint();
    CHECK(std::ranges::none_of(
      frame.items, [](const FrameItem& item) { return std::holds_alternative<Stroke>(item); }));
    return std::get<RoundedRect>(frame.items.front()).rect;
  };
  CHECK(fill(MenuButton({.icon = dots, .arrow = false})) == fill(Button({.icon = dots})));
  CHECK(fill(MenuButton({.label = "File", .icon = dots, .arrow = false})) ==
        fill(Button({.label = "File", .icon = dots})));
}

TEST_CASE("the arrow of a menu button has the color of the label") {
  const auto arrow = [](ButtonKind kind, bool disabled) {
    TestWindow window(MenuButton({.label = "File", .disabled = disabled, .kind = kind}));
    const Frame frame = window.Paint();
    return std::get<Stroke>(frame.items.back()).color;
  };
  CHECK(arrow(ButtonKind::kNormal, false) == kLightTheme.text);
  CHECK(arrow(ButtonKind::kPrimary, false) == kLightTheme.on_accent);
  CHECK(arrow(ButtonKind::kPrimary, true) == kLightTheme.disabled_text);
}

TEST_CASE("a flat menu button has no background until the pointer is on it") {
  TestWindow window(
    Column({.align = Align::kStart}, MenuButton({.label = "File", .kind = ButtonKind::kFlat})));
  const auto fill = [&window] {
    const Frame frame = window.Paint();
    return std::get<RoundedRect>(frame.items.at(0)).fill;
  };
  CHECK(fill() == Color{.alpha = 0});
  Send(window, PointerAction::kMove, 10, 10);
  CHECK(fill() == kLightTheme.button_hovered);
}

TEST_CASE("a click, Space, Enter and Down open the menu below the button") {
  Fixture f;
  SUBCASE("click") { f.Click(); }
  SUBCASE("Space") {
    f.Key(Key::kTab, true);
    f.Key(Key::kSpace, true);
    CHECK(f.opened() == 0);
    f.Key(Key::kSpace, false);
  }
  SUBCASE("Enter") {
    f.Key(Key::kTab, true);
    f.Key(Key::kEnter, true);
  }
  SUBCASE("Down") {
    f.Key(Key::kTab, true);
    f.Key(Key::kDown, true);
  }
  REQUIRE(f.opened() == 1);
  CHECK(f.asked == 1);
  const Rect& anchor = f.window.host.popups.back().anchor;
  CHECK(anchor.x == 0);
  CHECK(anchor.y == 0);
  CHECK(anchor.width > 0);
  CHECK(anchor.height > 0);
  CHECK(f.Fill() == kLightTheme.button_pressed);

  TestWindow& popup = f.Popup();
  popup.root.OnKey({.key = Key::kDown});
  popup.root.OnKey({.key = Key::kEnter});
  CHECK(f.chosen == std::vector<std::string>{"Open"});
  CHECK(f.window.host.popups_closed == 1);
  CHECK(f.Fill() != kLightTheme.button_pressed);
}

TEST_CASE("the items are asked for at each opening, and none open nothing") {
  Fixture f;
  f.items.clear();
  f.Click();
  CHECK(f.asked == 1);
  CHECK(f.opened() == 0);
  CHECK(f.Fill() == kLightTheme.button_hovered);
  f.items = {{.label = "New"}};
  f.Click();
  CHECK(f.asked == 2);
  CHECK(f.opened() == 1);
}

TEST_CASE("a menu button without items does nothing") {
  TestWindow window(Column({.align = Align::kStart}, MenuButton({.label = "File"})));
  window.Paint();
  Send(window, PointerAction::kMove, 10, 10);
  Press(window, 10, 10);
  Release(window, 10, 10);
  CHECK(window.host.popups.empty());
}

TEST_CASE("the menu follows its button") {
  Signal<bool> above(false);
  TestWindow window(Column({.align = Align::kStart}, If(above, [] { return Text("above"); }),
                           MenuButton({.label = "File", .items = [] {
                                         return std::vector<MenuItem>{{.label = "Open"}};
                                       }})));
  window.Paint();
  Send(window, PointerAction::kMove, 10, 10);
  Press(window, 10, 10);
  Release(window, 10, 10);
  REQUIRE(window.host.popups.size() == 1);
  above.set(true);
  window.Paint();
  REQUIRE(window.host.moves.size() == 1);
  CHECK(window.host.moves.back().y > 0);
}

TEST_CASE("disabling a menu button closes its menu") {
  Fixture f;
  f.Click();
  f.disabled.set(true);
  CHECK(f.window.host.popups_closed == 1);
  CHECK(f.Fill() == kLightTheme.button_disabled);
  f.Click();
  CHECK(f.opened() == 1);
}

TEST_CASE("an item may destroy the menu button") {
  Fixture f;
  f.items = {{.label = "Remove", .on_click = [&f] { f.shown.set(false); }}};
  f.Click();
  TestWindow& popup = f.Popup();
  popup.root.OnKey({.key = Key::kDown});
  popup.root.OnKey({.key = Key::kEnter});
  f.window.Paint();
  CHECK_FALSE(f.shown.get());
  CHECK(f.window.host.popups_closed == 1);
}

}  // namespace
}  // namespace mimikit
