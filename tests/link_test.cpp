#include <algorithm>
#include <chrono>
#include <cstddef>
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

TEST_CASE("the tooltip of a link comes before one around it") {
  TestWindow window(Column(
    {.align = Align::kStart},
    Tooltip(Link({.link = "a",
                  .on_link = [](const std::string&) {},
                  .link_tooltip = [](const std::string&) { return std::vector<TextPart>{}; }},
                 Box({.width = 60, .height = 20}, Text("banner"))),
            "around")));
  window.root.OnFocusChange(true);
  window.Paint();
  Send(window, PointerAction::kMove, 5, 5);
  window.host.now += std::chrono::milliseconds(500);
  CHECK(Filled(window.Paint(), kLightTheme.surface).empty());
}

TEST_CASE("a link in a row of a list is opened there, and is a control of its own") {
  const Signal<std::vector<int>> items{std::vector<int>{1}};
  const Signal<std::optional<int>> selected{std::optional<int>()};
  Log opened;
  const auto open = [&opened](const std::string& link) { opened.push_back(link); };
  bool alone = false;
  SUBCASE("beside a text") {}
  SUBCASE("as all there is") { alone = true; }
  TestWindow window(ListView(
    items, [](int item) { return item; },
    [&](const Signal<int>&) {
      Element link = Link({.link = "a", .on_link = open, .accessible_name = "named"},
                          Box({.width = 60, .height = 20}, Text("banner")));
      return alone ? Tooltip(std::move(link), "tip")
                   : Row({.align = Align::kStart}, std::move(link), Text("beside"));
    },
    {.selected = selected}));
  window.root.OnFocusChange(true);
  window.Paint();
  const std::vector<AccessibleNode> nodes = window.root.GetAccessibleTree().nodes;
  const auto link = std::ranges::find(nodes, Role::kLink, &AccessibleNode::role);
  const auto item = std::ranges::find(nodes, Role::kListItem, &AccessibleNode::role);
  REQUIRE(link != nodes.end());
  REQUIRE(item != nodes.end());
  CHECK(link->name == "named");
  CHECK(link->description == (alone ? "tip" : ""));
  CHECK(item->name == (alone ? "" : "beside"));
  CHECK(item->description.empty());

  const Point middle{.x = link->bounds.x + 30, .y = link->bounds.y + 10};
  Send(window, PointerAction::kMove, middle.x, middle.y);
  const size_t without = Filled(window.Paint(), kLightTheme.surface).size();
  window.host.now += std::chrono::milliseconds(500);
  CHECK(Filled(window.Paint(), kLightTheme.surface).size() == without + 1);
  Press(window, middle.x, middle.y);
  Release(window, middle.x, middle.y);
  CHECK(opened == Log{"a"});
}

TEST_CASE("a link that leads nowhere leaves the pointer to what is below it, as its content does") {
  const Signal<std::string> link{std::string("a")};
  int clicks = 0;
  int opened = 0;
  TestWindow window(Stack(
    {}, Clickable({.on_click = [&] { ++clicks; }}, Box({.width = 60, .height = 60}, Text(""))),
    Link({.link = link, .on_link = [&](const std::string&) { ++opened; }},
         Column({}, Text("above")))));
  window.root.OnFocusChange(true);
  window.Paint();
  const auto click = [&] {
    Press(window, 50, 50);
    Release(window, 50, 50);
  };
  click();
  CHECK(opened == 1);
  link.set("");
  window.Paint();
  click();
  CHECK(clicks == 1);
  CHECK(opened == 1);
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
