#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "scene/frame.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// A window with the focus that shows one selectable text.
struct Shown {
  explicit Shown(Prop<std::string> text, int max_lines = 0, float width = 200) : width_(width) {
    std::unique_ptr<Widget> made =
      Text(std::move(text), {.max_lines = max_lines, .selectable = true}).Take();
    widget = made.get();
    window.emplace(Element(std::move(made)));
    window->root.OnFocusChange(true);
    Paint();
  }

  Frame Paint() { return window->Paint(width_, 100); }

  void Press(float x, float y, int clicks = 1, KeyModifiers modifiers = {}) {
    window->root.OnPointer({.action = PointerAction::kPress,
                            .position = {.x = x, .y = y},
                            .button = PointerButton::kPrimary,
                            .modifiers = modifiers,
                            .clicks = clicks});
  }
  void Move(float x, float y) { Send(*window, PointerAction::kMove, x, y); }
  void Release(float x, float y) { mimikit::Release(*window, x, y); }

  // Drags from one point to another and returns what that selects, which is nothing if empty.
  std::string Drag(Point from, Point to) {
    window->host.primary.clear();
    Press(from.x, from.y);
    Move(to.x, to.y);
    Release(to.x, to.y);
    return window->host.primary;
  }

  std::vector<Rect> Selection() { return Filled(Paint(), kLightTheme.selection); }

  float width_;
  Widget* widget = nullptr;
  std::optional<TestWindow> window;
};

// The middle of a line, counted from 0.
float Row(int line) { return (static_cast<float>(line) + 0.5F) * LineHeight(); }

TEST_CASE("a drag selects text, shows it and offers it to the primary selection") {
  Shown shown("Hello world");
  shown.Press(Width("He"), Row(0));
  shown.Move(Width("Hello"), Row(0));
  CHECK(shown.window->host.primary.empty());
  const std::vector<Rect> rects = shown.Selection();
  REQUIRE(rects.size() == 1);
  CHECK(rects[0].x == doctest::Approx(Width("He")).epsilon(0.05));
  shown.Release(Width("Hello"), Row(0));
  CHECK(shown.window->host.primary == "llo");
  CHECK(shown.window->host.clipboard.empty());
}

TEST_CASE("a click selects nothing and leaves the primary selection alone") {
  Shown shown("Hello world");
  shown.window->host.primary = "before";
  shown.Press(Width("He"), Row(0));
  shown.Release(Width("He"), Row(0));
  CHECK(shown.window->host.primary == "before");
  CHECK(shown.Selection().empty());
}

TEST_CASE("selectable text takes the focus by a press but is no tab stop") {
  Shown shown("Hello");
  CHECK(shown.widget->focusable());
  CHECK(!shown.widget->tab_stop());
  CHECK(shown.widget->text_input() == nullptr);
  CHECK(shown.widget->cursor({}) == CursorShape::kText);
}

TEST_CASE("a plain Text takes neither the focus nor a selection") {
  std::unique_ptr<Widget> made = Text("Hello world").Take();
  Widget* const widget = made.get();
  TestWindow window{Element(std::move(made))};
  window.root.OnFocusChange(true);
  window.Paint();
  CHECK(!widget->focusable());
  CHECK(widget->cursor({}) == CursorShape::kDefault);
  Press(window, 1, 5);
  Send(window, PointerAction::kMove, 60, 5);
  Release(window, 60, 5);
  CHECK(window.host.primary.empty());
  CHECK(Filled(window.Paint(), kLightTheme.selection).empty());
}

TEST_CASE("the selection is shown only while the window has the focus") {
  Shown shown("Hello world");
  shown.Drag({.x = 0, .y = Row(0)}, {.x = Width("Hello"), .y = Row(0)});
  CHECK(!shown.Selection().empty());
  shown.window->root.OnFocusChange(false);
  CHECK(shown.Selection().empty());
  shown.window->root.OnFocusChange(true);
  CHECK(!shown.Selection().empty());
}

TEST_CASE("a drag selects across lines, and past the first and last one stays on them") {
  Shown shown("one\ntwo\nthree");
  CHECK(shown.Drag({.x = Width("o"), .y = Row(0)}, {.x = Width("th"), .y = Row(2)}) ==
        "ne\ntwo\nth");
  CHECK(shown.Selection().size() == 3);
  CHECK(shown.Drag({.x = Width("tw"), .y = Row(1)}, {.x = Width("o"), .y = -50}) == "ne\ntw");
  CHECK(shown.Drag({.x = Width("tw"), .y = Row(1)}, {.x = Width("th"), .y = 90}) == "o\nth");
}

TEST_CASE("a drag selects across wrapped lines") {
  Shown shown("aaaa bbbb cccc", 0, Width("aaaa bbbb") + 1);
  CHECK(shown.Drag({.x = Width("aa"), .y = Row(0)}, {.x = Width("cc"), .y = Row(1)}) ==
        "aa bbbb cc");
  CHECK(shown.Selection().size() == 2);
}

TEST_CASE("two clicks select words and three paragraphs, and a drag goes on by them") {
  Shown shown("alpha beta gamma\ndelta");
  shown.Press(Width("alpha b"), Row(0), 2);
  shown.Release(Width("alpha b"), Row(0));
  CHECK(shown.window->host.primary == "beta");

  shown.Press(Width("alpha b"), Row(0), 2);
  shown.Move(Width("al"), Row(0));
  shown.Release(Width("al"), Row(0));
  CHECK(shown.window->host.primary == "alpha beta");

  shown.Press(Width("al"), Row(0), 3);
  shown.Release(Width("al"), Row(0));
  CHECK(shown.window->host.primary == "alpha beta gamma");

  shown.Press(Width("al"), Row(0), 3);
  shown.Move(Width("de"), Row(1));
  shown.Release(Width("de"), Row(1));
  CHECK(shown.window->host.primary == "alpha beta gamma\ndelta");
}

TEST_CASE("two clicks past the end of a wrapped line select its last word") {
  Shown shown("aaaa bbbb cccc", 0, Width("aaaa bbbb") + 1);
  shown.Press(shown.width_ - 0.5F, Row(0), 2);
  shown.Release(shown.width_ - 0.5F, Row(0));
  // What is between two words counts as one, too.
  CHECK(shown.window->host.primary.find('c') == std::string::npos);
  CHECK(!shown.window->host.primary.empty());
}

TEST_CASE("Shift and a press extend the selection") {
  Shown shown("Hello world");
  shown.Press(Width("Hello"), Row(0), 1, {.shift = true});
  shown.Release(Width("Hello"), Row(0));
  CHECK(shown.window->host.primary == "Hello");
  shown.Press(Width("He"), Row(0), 1, {.shift = true});
  shown.Release(Width("He"), Row(0));
  CHECK(shown.window->host.primary == "He");
}

TEST_CASE("a drag never splits a letter with combining marks") {
  // "Tiếng Việt" with the marks as code points of their own.
  const std::string text = "Ti\u0065\u0302\u0301ng Vi\u0065\u0323\u0302t";
  const std::vector<std::string> letters = {"T", "i", "\u0065\u0302\u0301", "n", "g", " ",
                                            "V", "i", "\u0065\u0323\u0302", "t"};
  std::vector<std::string> prefixes = {""};
  for (const std::string& letter : letters) {
    prefixes.push_back(prefixes.back() + letter);
  }
  Shown shown(text);
  std::vector<std::string> seen;
  const int steps = static_cast<int>(Width(text) * 2) + 4;  // Half a pixel each.
  for (int step = 0; step <= steps; ++step) {
    const float x = static_cast<float>(step) / 2;
    const std::string selected = shown.Drag({.x = 0, .y = Row(0)}, {.x = x, .y = Row(0)});
    CHECK(std::ranges::find(prefixes, selected) != prefixes.end());
    if (std::ranges::find(seen, selected) == seen.end()) {
      seen.push_back(selected);
    }
  }
  CHECK(seen == prefixes);
}

TEST_CASE("a drag over right-to-left text selects from the right") {
  const std::string text = "\u05E9\u05DC\u05D5\u05DD";
  Shown shown(text);
  const std::string two = "\u05E9\u05DC";
  CHECK(shown.Drag({.x = 199.5F, .y = Row(0)}, {.x = 200 - Width(two), .y = Row(0)}) == two);
  const std::vector<Rect> rects = shown.Selection();
  REQUIRE(rects.size() == 1);
  CHECK(rects[0].x + rects[0].width == doctest::Approx(200).epsilon(0.01));
}

TEST_CASE("a drag over cut text reaches only to the cut") {
  const std::string text = "alpha beta gamma delta";
  Shown shown(text, 1, Width("alpha beta"));
  const std::string selected =
    shown.Drag({.x = 0, .y = Row(0)}, {.x = shown.width_ + 50, .y = Row(2)});
  CHECK(!selected.empty());
  CHECK(selected.size() < Width("alpha beta"));
  CHECK(text.starts_with(selected));
  CHECK(selected.find("gamma") == std::string::npos);
  CHECK(shown.Selection().size() == 1);
  // Past the ellipsis, the last word in view.
  shown.Press(shown.width_ - 0.5F, Row(0), 2);
  shown.Release(shown.width_ - 0.5F, Row(0));
  CHECK(shown.window->host.primary.find("gamma") == std::string::npos);
}

TEST_CASE("tabs are spaces in what is selected") {
  Shown shown("a\tb\r\nc");
  shown.Press(0, Row(0), 3);
  shown.Move(Width("c"), Row(1));
  shown.Release(Width("c"), Row(1));
  CHECK(shown.window->host.primary == "a b\nc");
}

TEST_CASE("a new text drops the selection and ends a drag") {
  Signal<std::string> text{"Hello world"};
  Shown shown{text};
  shown.Press(0, Row(0));
  shown.Move(Width("Hello"), Row(0));
  CHECK(!shown.Selection().empty());
  text.set("Bye");
  CHECK(shown.Selection().empty());
  shown.Move(Width("By"), Row(0));
  CHECK(shown.Selection().empty());
  shown.Release(Width("By"), Row(0));
  CHECK(shown.window->host.primary.empty());
  CHECK(shown.Drag({.x = 0, .y = Row(0)}, {.x = Width("By"), .y = Row(0)}) == "By");
}

TEST_CASE("a press on selectable text in a list row does not select the row") {
  for (const bool selectable : {false, true}) {
    CAPTURE(selectable);
    Signal<std::optional<int>> selected{std::nullopt};
    TestWindow window(ListView(
      std::vector<int>{1, 2}, [](int item) { return item; },
      [selectable](const Signal<int>& /*item*/) {
        return Text("Hello", {.selectable = selectable});
      },
      {.selected = selected}));
    window.root.OnFocusChange(true);
    window.Paint();
    Press(window, 5, 5);
    Release(window, 5, 5);
    CHECK(selected.Peek().has_value() == !selectable);
  }
}

}  // namespace
}  // namespace mimikit
