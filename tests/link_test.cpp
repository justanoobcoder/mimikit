#include <chrono>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "core/accessibility.hpp"
#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// A link of 60 by 20 at the top left, and a button below.
struct Fixture {
  explicit Fixture(bool opens = true) {
    LinkOptions options{.link = link};
    if (opens) {
      options.on_link = [this](const std::string& target) { opened.push_back(target); };
    }
    window.emplace(
      Column({.align = Align::kStart},
             Link(std::move(options), Box({.width = 60, .height = 20}, Text("banner"))),
             Button({.label = "after"})));
    window->root.OnFocusChange(true);
    window->Paint();
  }

  void Click(float x) {
    Press(*window, x, 5);
    Release(*window, x, 5);
  }

  // The rectangles in the frame, without the button.
  std::vector<RoundedRect> Rects() {
    std::vector<RoundedRect> rects;
    for (const FrameItem& item : window->Paint().items) {
      const auto* rect = std::get_if<RoundedRect>(&item);
      if (rect != nullptr && rect->rect.y < 20) {
        rects.push_back(*rect);
      }
    }
    return rects;
  }

  std::vector<AccessibleNode> Nodes() {
    window->Paint();
    return window->root.GetAccessibleTree().nodes;
  }

  Signal<std::string> link{std::string("first")};
  Log opened;
  std::optional<TestWindow> window;
};

TEST_CASE("any content can be a link, opened by the pointer and Enter, but not by Space") {
  Fixture f;
  f.Click(5);
  CHECK(f.opened == Log{"first"});
  CHECK(f.window->host.cursors.back() == CursorShape::kPointer);
  f.Click(100);  // Beside it.
  Press(*f.window, 5, 5);
  Release(*f.window, 100, 5);
  CHECK(f.opened.size() == 1);
  Down(*f.window, Key::kTab);
  Down(*f.window, Key::kTab, {.shift = true});
  Down(*f.window, Key::kEnter);
  CHECK(f.opened.size() == 2);
  Down(*f.window, Key::kSpace);
  f.window->root.OnKey({.key = Key::kSpace, .pressed = false});
  Down(*f.window, Key::kEnter, {.control = true});
  CHECK(f.opened.size() == 2);
}

TEST_CASE("a link looks like its content, but for the focus ring") {
  Fixture f;
  Send(*f.window, PointerAction::kMove, 5, 5);
  CHECK(f.Rects().empty());
  Press(*f.window, 5, 5);
  CHECK(f.Rects().empty());
  Release(*f.window, 5, 5);
  CHECK(Runs(f.window->Paint()).at(0).color == kLightTheme.text);
  Down(*f.window, Key::kTab);
  Down(*f.window, Key::kTab, {.shift = true});
  const std::vector<RoundedRect> rects = f.Rects();
  REQUIRE(rects.size() == 1);
  CHECK(rects[0].border_color == kLightTheme.ring);
}

TEST_CASE("the tooltip of a link shows where it leads, and goes when that changes") {
  Fixture f;
  const auto tips = [&f] { return Filled(f.window->Paint(), kLightTheme.surface).size(); };
  Send(*f.window, PointerAction::kMove, 5, 5);
  const size_t without = tips();
  f.window->host.now += std::chrono::milliseconds(500);
  CHECK(tips() == without + 1);
  f.link.set("second");
  CHECK(tips() == without);
}

TEST_CASE("the context menu of a link copies it") {
  Fixture f;
  f.window->root.OnPointer(
    {.action = PointerAction::kPress, .position = {5, 5}, .button = PointerButton::kSecondary});
  REQUIRE(f.window->host.popups.size() == 1);
  TestPopup& opened = f.window->host.popups[0];
  TestWindow menu(std::move(opened.content));
  menu.root.set_popup();
  menu.root.OnFocusChange(true);
  menu.Paint(opened.size.width, opened.size.height);
  Down(menu, Key::kDown);
  Down(menu, Key::kEnter);
  CHECK(f.window->host.clipboard == "first");
  CHECK(f.opened.empty());
}

TEST_CASE("without a link or something to open it, there is only the content") {
  bool opens = true;
  SUBCASE("no link") {}
  SUBCASE("no function") { opens = false; }
  Fixture f(opens);
  Down(*f.window, Key::kTab);
  if (opens) {
    f.link.set("");
  }
  f.Click(5);
  CHECK(f.opened.empty());
  const std::vector<CursorShape>& cursors = f.window->host.cursors;
  CHECK((cursors.empty() || cursors.back() == CursorShape::kDefault));
  CHECK(f.Rects().empty());
  const std::vector<AccessibleNode> nodes = f.Nodes();
  REQUIRE(nodes.size() == 3);
  CHECK(nodes[1].role == Role::kText);
}

TEST_CASE("a link that changes during a press is not opened") {
  Fixture f;
  Press(*f.window, 5, 5);
  f.link.set("second");
  Release(*f.window, 5, 5);
  CHECK(f.opened.empty());
  f.Click(5);
  CHECK(f.opened == Log{"second"});
}

TEST_CASE("assistive technology is told of a link, its target and what is in it") {
  Fixture f;
  const std::vector<AccessibleNode> nodes = f.Nodes();
  REQUIRE(nodes.size() == 3);  // The window, the link and the button.
  const AccessibleNode& link = nodes[1];
  CHECK(link.role == Role::kLink);
  CHECK(link.name == "banner");
  CHECK(link.link == AccessibleLink{.target = "first"});
  CHECK(link.has_menu);
  CHECK(link.bounds == Rect{0, 0, 60, 20});
  CHECK(f.window->root.Perform(link.id, {.kind = AccessibleAction::Kind::kClick}));
  CHECK(f.opened == Log{"first"});
  CHECK(f.window->root.Perform(link.id, {.kind = AccessibleAction::Kind::kFocus}));
  CHECK(f.Nodes()[1].states.focused);
}

}  // namespace
}  // namespace mimikit
