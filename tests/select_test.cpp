#include <cstddef>
#include <functional>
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

using Texts = std::vector<std::string>;

// A window with a Select, and what is in its popup as if it were shown.
struct Fixture {
  explicit Fixture(Texts texts = {"one", "two", "three"})
      : items(std::move(texts)),
        window(Column(
          {.align = Align::kStart}, If(shown, [this] {
            return Select(
              {.items = items, .selected = selected, .placeholder = "none", .disabled = disabled});
          }))) {
    window.root.OnFocusChange(true);
    window.Paint(300, 200);
  }

  void Click() {
    Press(window, 10, 10);
    Release(window, 10, 10);
  }
  // Opens the popup and shows it.
  TestWindow& Open() {
    Click();
    REQUIRE_FALSE(window.host.popups.empty());
    TestPopup& asked = window.host.popups.back();
    popup.emplace(std::move(asked.content));
    popup->root.set_popup();
    popup->root.OnFocusChange(true);
    PaintPopup();
    return *popup;
  }
  Frame PaintPopup() {
    const Size size = window.host.popups.back().size;
    return popup->Paint(size.width, size.height);
  }
  // How often the popup was closed.
  int closed() const { return window.host.popups_closed; }

  Signal<Texts> items;
  Signal<int> selected{1};
  Signal<bool> disabled{false};
  Signal<bool> shown{true};
  TestWindow window;
  std::optional<TestWindow> popup;
};

// Where the marked row is, or an empty Rect.
Rect Marked(const Frame& frame) {
  for (const FrameItem& item : frame.items) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    if (rect != nullptr && rect->fill == kLightTheme.accent) {
      return rect->rect;
    }
  }
  return {};
}

float RowHeight() { return TextSize("one").height + (2 * style::kOptionPadding); }

TEST_CASE("a Select shows the chosen item or its placeholder") {
  Fixture f;
  const auto shown = [&] { return Runs(f.window.Paint(300, 200)); };
  const size_t two = shown().at(0).glyphs.size();
  CHECK(two == 3);
  CHECK(shown().at(0).color == kLightTheme.text);
  f.selected.set(2);
  CHECK(shown().at(0).glyphs.size() == 5);
  f.selected.set(7);
  CHECK(shown().at(0).glyphs.size() == 4);
  CHECK(shown().at(0).color == kLightTheme.placeholder);
  f.selected.set(-1);
  CHECK(shown().at(0).color == kLightTheme.placeholder);
  f.items.set({});
  CHECK(shown().at(0).glyphs.size() == 4);
}

TEST_CASE("a click opens a popup as wide as the Select and as high as the items") {
  Fixture f;
  f.Click();
  REQUIRE(f.window.host.popups.size() == 1);
  const TestPopup& popup = f.window.host.popups.front();
  CHECK(popup.anchor.x == 0);
  CHECK(popup.anchor.width == style::kFieldWidth);
  CHECK(popup.size.width == style::kFieldWidth);
  CHECK(popup.size.height >= (3 * RowHeight()) + (2 * style::kPopupPadding));
  CHECK(popup.size.height <= (3 * RowHeight()) + (2 * style::kPopupPadding) + 1);
}

TEST_CASE("a popup that a key opens ends the hover of the pointer elsewhere") {
  Log log;
  TestWindow window(Column({.align = Align::kStart}, Element(std::make_unique<Control>(&log, "a")),
                           Select({.items = Texts{"one"}, .selected = Signal<int>(0)})));
  window.root.OnFocusChange(true);
  window.Paint(300, 200);
  Send(window, PointerAction::kMove, 5, 5);
  Down(window, Key::kTab);
  Down(window, Key::kTab);
  window.Paint(300, 200);
  log.clear();
  window.host.invalidations = 0;
  Down(window, Key::kEnter);
  REQUIRE(window.host.popups.size() == 1);
  CHECK(window.host.invalidations == 1);
  window.Paint(300, 200);
  CHECK(log == Log{"a out"});
}

TEST_CASE("the popup of a Select with many items has a limit and shows the chosen one") {
  Texts many;
  for (int i = 0; i < 1000; ++i) {
    many.push_back(std::to_string(i));
  }
  Fixture f(many);
  f.selected.set(500);
  f.window.Paint(300, 200);
  f.Open();
  CHECK(f.window.host.popups.back().size.height == style::kPopupMaxHeight);
  const Rect marked = Marked(f.PaintPopup());
  CHECK(marked.height > 0);
  CHECK(marked.y >= style::kPopupPadding - 1);
  CHECK(marked.y + marked.height <= style::kPopupMaxHeight - style::kPopupPadding + 1);
}

TEST_CASE("the keys choose in the popup") {
  Fixture f;
  TestWindow& popup = f.Open();
  Down(popup, Key::kDown);
  CHECK(f.selected.Peek() == 1);  // Not yet.
  CHECK(f.closed() == 0);
  Down(popup, Key::kEnter);
  CHECK(f.selected.Peek() == 2);
  CHECK(f.closed() == 1);
  // It opens again.
  f.Open();
  CHECK(f.window.host.popups.size() == 2);
}

TEST_CASE("Escape closes the popup and chooses nothing") {
  Fixture f;
  TestWindow& popup = f.Open();
  Down(popup, Key::kDown);
  Down(popup, Key::kEscape);
  CHECK(f.selected.Peek() == 1);
  CHECK(f.closed() == 1);
}

TEST_CASE("the row under the pointer is marked, and a release chooses it") {
  Fixture f;
  TestWindow& popup = f.Open();
  const float third = style::kPopupPadding + (2.5F * RowHeight());
  Send(popup, PointerAction::kMove, 20, third);
  CHECK(Marked(f.PaintPopup()).y == doctest::Approx(third - (RowHeight() / 2)).epsilon(0.05));
  CHECK(f.selected.Peek() == 1);
  Press(popup, 20, third);
  CHECK(f.closed() == 0);
  Release(popup, 20, third);
  CHECK(f.selected.Peek() == 2);
  CHECK(f.closed() == 1);
}

TEST_CASE("a release outside of the rows chooses nothing") {
  Fixture f;
  TestWindow& popup = f.Open();
  Press(popup, 20, 20);
  Release(popup, 20, 500);
  CHECK(f.selected.Peek() == 1);
  CHECK(f.closed() == 0);
}

TEST_CASE("Up and Down choose without a popup, and Space and Enter open it") {
  Fixture f;
  Down(f.window, Key::kTab);
  Down(f.window, Key::kDown);
  CHECK(f.selected.Peek() == 2);
  Down(f.window, Key::kDown);
  CHECK(f.selected.Peek() == 2);
  Down(f.window, Key::kUp);
  CHECK(f.selected.Peek() == 1);
  f.selected.set(-1);
  Down(f.window, Key::kUp);
  CHECK(f.selected.Peek() == 2);
  f.selected.set(-1);
  Down(f.window, Key::kDown);
  CHECK(f.selected.Peek() == 0);
  f.items.set({});
  Down(f.window, Key::kDown);
  CHECK(f.selected.Peek() == 0);
  CHECK(f.window.host.popups.empty());
  f.items.set({"one", "two"});
  Down(f.window, Key::kEnter);
  CHECK(f.window.host.popups.size() == 1);
  f.window.root.OnPopupClosed();
  Down(f.window, Key::kSpace);
  f.window.root.OnKey({.key = Key::kSpace, .pressed = false});
  CHECK(f.window.host.popups.size() == 2);
}

TEST_CASE("the popup closes when its Select is disabled, goes away or moves and cannot follow") {
  Fixture f;
  SUBCASE("goes away") { f.shown.set(false); }
  SUBCASE("is disabled") { f.disabled.set(true); }
  SUBCASE("moves and cannot follow") {
    f.window.host.can_move = false;
    f.Open();
    f.window.Paint(300, 200);
    CHECK(f.closed() == 0);
    f.window.Paint(150, 200);
    CHECK(f.closed() == 1);
    f.Open();
    CHECK(f.window.host.popups.size() == 2);
    return;
  }
  // Again, with the popup open, whose content then outlives the Select.
  f.shown.set(true);
  f.disabled.set(false);
  f.window.Paint(300, 200);
  TestWindow& popup = f.Open();
  SUBCASE("while it is open") {
    f.shown.set(false);
    CHECK(f.closed() == 1);
    Down(popup, Key::kDown);
    Down(popup, Key::kEnter);
    CHECK(f.selected.Peek() == 2);
    CHECK(f.closed() == 1);
  }
  SUBCASE("disabled while it is open") {
    f.disabled.set(true);
    CHECK(f.closed() == 1);
    f.disabled.set(false);
    f.Open();
    Down(*f.popup, Key::kEscape);
    CHECK(f.closed() == 2);
  }
}

TEST_CASE("the popup follows its Select, to what is seen of it") {
  // A Select in a list that shows 100 of its height, with 40 above the Select.
  const Signal<int> selected{0};
  Probed above(0, 40);
  Probed below(0, 300);
  TestWindow window(Scroll(Column({.align = Align::kStart}, std::move(above.element),
                                  Select({.items = Texts{"one", "two"}, .selected = selected}),
                                  std::move(below.element))));
  window.root.OnFocusChange(true);
  window.Paint(300, 100);
  Press(window, 10, 50);
  Release(window, 10, 50);
  REQUIRE(window.host.popups.size() == 1);
  const Rect whole = window.host.popups[0].anchor;
  CHECK(whole.y == 40);
  const auto scroll = [&window](float by) {
    window.root.OnScroll({.position = {.x = 10, .y = 10}, .delta = {.y = by}});
    window.Paint(300, 100);
  };

  SUBCASE("scrolled") {
    scroll(30);
    REQUIRE(window.host.moves.size() == 1);
    CHECK(window.host.moves[0] ==
          Rect{.x = whole.x, .y = 10, .width = whole.width, .height = whole.height});
    // Nothing moved, so it is not asked for again.
    window.root.Invalidate();
    window.Paint(300, 100);
    CHECK(window.host.moves.size() == 1);
  }
  SUBCASE("partly out of view") {
    scroll(50);
    REQUIRE(window.host.moves.size() == 1);
    CHECK(window.host.moves[0] ==
          Rect{.x = whole.x, .y = 0, .width = whole.width, .height = whole.height - 10});
    window.Paint(100, 100);
    CHECK(window.host.moves.back().width == 100);
    CHECK(window.host.popups_closed == 0);
  }
  SUBCASE("out of view") {
    scroll(40 + whole.height);
    CHECK(window.host.popups_closed == 1);
    CHECK(window.host.moves.empty());
  }
  SUBCASE("cannot follow") {
    window.host.can_move = false;
    scroll(30);
    CHECK(window.host.popups_closed == 1);
  }
}

TEST_CASE("a Select that is out of view opens its popup by its whole place, and it stays") {
  Probed below(0, 300);
  TestWindow window(Scroll(
    Column({.align = Align::kStart}, Select({.items = Texts{"one"}}), std::move(below.element))));
  window.root.OnFocusChange(true);
  window.Paint(300, 100);
  Down(window, Key::kTab);
  window.Paint(300, 100);
  window.root.OnScroll({.position = {.x = 10, .y = 10}, .delta = {.y = 200}});
  window.Paint(300, 100);
  Down(window, Key::kEnter);
  REQUIRE(window.host.popups.size() == 1);
  CHECK(window.host.popups[0].anchor.y == -200);
  window.Paint(300, 100);
  CHECK(window.host.popups_closed == 0);
}

TEST_CASE("items that change while the popup is open change in it") {
  Fixture f;
  f.Open();
  CHECK(Runs(f.PaintPopup()).size() == 3);
  f.items.set({"one"});
  CHECK(Runs(f.PaintPopup()).size() == 1);
  f.items.set({});
  CHECK(Runs(f.PaintPopup()).empty());
  Down(*f.popup, Key::kEnter);
  Down(*f.popup, Key::kEscape);
  CHECK(f.closed() == 1);
}

TEST_CASE("the keys work before the first frame of the popup") {
  Fixture f;
  f.Click();
  f.popup.emplace(std::move(f.window.host.popups.back().content));
  f.popup->root.set_popup();
  Down(*f.popup, Key::kDown);
  Down(*f.popup, Key::kEnter);
  CHECK(f.selected.Peek() == 2);
}

TEST_CASE("the popup closes when the page of its dialog goes away") {
  const Signal<bool> shown{true};
  const Signal<bool> open{true};
  TestWindow window(Column({}, If(shown, [open] {
                             return Dialog({.open = open},
                                           [] { return Select({.items = Texts{"one", "two"}}); });
                           })));
  window.root.OnFocusChange(true);
  window.Paint(400, 300);
  Down(window, Key::kEnter);
  REQUIRE(window.host.popups.size() == 1);
  shown.set(false);
  CHECK(window.host.popups_closed == 1);
  window.Paint(400, 300);
}

// Types `text`, as a press of a key with that letter does.
void Type(TestWindow& window, const std::string& text) {
  window.root.OnKey({.key = text == " " ? Key::kSpace : Key::kUnknown, .text = text});
}

TEST_CASE("typing chooses in a closed Select, and Space is then typed too") {
  Fixture f({"Huế", "Đà Lạt", "Đà Nẵng"});
  Down(f.window, Key::kTab);
  f.selected.set(-1);
  Type(f.window, "d");
  CHECK(f.selected.Peek() == 1);
  Type(f.window, "a");
  Type(f.window, " ");
  f.window.root.OnKey({.key = Key::kSpace, .pressed = false});
  Type(f.window, "n");
  CHECK(f.selected.Peek() == 2);
  CHECK(f.window.host.popups.empty());
}

TEST_CASE("Space opens a Select before anything is typed") {
  Fixture f;
  Down(f.window, Key::kTab);
  Type(f.window, " ");
  f.window.root.OnKey({.key = Key::kSpace, .pressed = false});
  CHECK(f.window.host.popups.size() == 1);
  CHECK(f.selected.Peek() == 1);
}

TEST_CASE("a disabled Select ignores typing") {
  Fixture f;
  Down(f.window, Key::kTab);
  f.disabled.set(true);
  Type(f.window, "t");
  CHECK(f.selected.Peek() == 1);
}

TEST_CASE("typing marks a row in the popup, and Enter chooses it") {
  Fixture f;
  TestWindow& popup = f.Open();
  const float second = Marked(f.PaintPopup()).y;
  Type(popup, "t");
  Type(popup, "h");
  CHECK(Marked(f.PaintPopup()).y > second);
  CHECK(f.selected.Peek() == 1);
  Down(popup, Key::kEnter);
  CHECK(f.selected.Peek() == 2);
  CHECK(f.closed() == 1);
}

TEST_CASE("a Select without items opens nothing") {
  TestWindow window(Column({}, Select({.placeholder = "none"})));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 10, 10);
  Release(window, 10, 10);
  Down(window, Key::kEnter);
  CHECK(window.host.popups.empty());
}

}  // namespace
}  // namespace mimikit
