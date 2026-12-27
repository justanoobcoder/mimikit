#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/painter.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

constexpr KeyModifiers kShift{.shift = true};
constexpr KeyModifiers kControl{.control = true};

// A window with the focus that shows `content`.
struct Area {
  explicit Area(Element content) {
    window.emplace(std::move(content));
    window->root.OnFocusChange(true);
    Paint();
  }

  Frame Paint() { return window->Paint(200, 100); }
  void Press(float x, int line, int clicks = 1, KeyModifiers modifiers = {}) {
    window->root.OnPointer({.action = PointerAction::kPress,
                            .position = {.x = x, .y = Row(line)},
                            .button = PointerButton::kPrimary,
                            .modifiers = modifiers,
                            .clicks = clicks});
  }
  void Move(float x, int line) { Send(*window, PointerAction::kMove, x, Row(line)); }
  void Release(float x, int line) { mimikit::Release(*window, x, Row(line)); }
  // Returns what is offered to the middle button after a drag.
  std::string Drag(float from_x, int from, float to_x, int to, int clicks = 1) {
    window->host.primary.clear();
    Press(from_x, from, clicks);
    Move(to_x, to);
    Release(to_x, to);
    return window->host.primary;
  }
  std::string Copied() {
    window->host.clipboard.clear();
    Down(*window, Key::kC, kControl);
    return window->host.clipboard;
  }
  // How many texts show a selection, where each has one line.
  size_t Shown() { return Filled(Paint(), kLightTheme.selection).size(); }

  // The middle of a line, counted from 0.
  static float Row(int line) { return (static_cast<float>(line) + 0.5F) * LineHeight(); }

  std::optional<TestWindow> window;
};

Element Line(Prop<std::string> text) { return Text(std::move(text), {.selectable = true}); }

Element Lines() {
  return SelectionArea(
    Column({}, Line("alpha one"), Line("beta two"),
           RichText(std::vector<TextPart>{{.text = "gamma "}, {.text = "three", .weight = 700}},
                    {.text = {.selectable = true}})));
}

TEST_CASE("a selection goes by the fill below it and not by the theme") {
  const Color white{1, 1, 1};
  const Color ink{0.1F, 0.1F, 0.1F};
  const auto line = [](Color color) {
    return RichText(std::vector<TextPart>{{.text = "one two", .underline = true}},
                    {.text = {.color = color, .selectable = true}});
  };
  Area area(SelectionArea(Box({.fill = white}, Column({}, line(ink), line(white)))));
  area.window->root.set_theme(kDarkTheme);
  area.Drag(0, 0, Width("one"), 1);
  const Frame frame = area.Paint();
  const Color selection = SelectionOn(kDarkTheme, white);
  CHECK(Filled(frame, kDarkTheme.selection).empty());
  CHECK(Filled(frame, selection).size() == 2);
  // The black letters keep their color. The white ones and their line change where they are
  // selected, and only there.
  const std::vector<GlyphRun> runs = Runs(frame);
  REQUIRE(runs.size() == 3);
  CHECK(runs[0].color == ink);
  CHECK(runs[1].color == ReadableOn(selection, white));
  CHECK(runs[1].color != white);
  CHECK(runs[1].glyphs.size() == 3);
  CHECK(runs[2].color == white);
  CHECK(Filled(frame, runs[1].color).size() == 1);
}

TEST_CASE("a selection goes by what a translucent fill or a gradient shows") {
  const auto selection = [](const Theme& theme, BoxOptions outer, BoxOptions inner) {
    Area area(Box(std::move(outer), Box(std::move(inner), Line("one two"))));
    area.window->root.set_theme(theme);
    area.Drag(0, 0, Width("one"), 0);
    return Filled(area.Paint(), theme.selection).empty();
  };
  const Color faint{1, 1, 1, 0.1F};
  // Still dark on the text color of the light theme, and still light on white.
  CHECK(selection(kLightTheme, {.fill = ThemeColor::kText}, {.fill = faint}));
  CHECK(selection(kDarkTheme, {.fill = Color{1, 1, 1}}, {.fill = Color{0, 0, 0, 0.1F}}));
  CHECK_FALSE(selection(kDarkTheme, {}, {.fill = faint}));
  CHECK(selection(kDarkTheme, {}, {.fill = Color{1, 1, 1}, .fill_end = Color{0.8F, 0.8F, 0.8F}}));
}

TEST_CASE("a SelectionArea can have a color of its own") {
  const Color yellow{1, 0.9F, 0.2F};
  const Signal<ThemedColor> color{ThemedColor(yellow)};
  Area area(SelectionArea({.color = color}, Box({.fill = Color{}}, Line("one two"))));
  area.window->root.set_theme(kDarkTheme);
  area.Drag(0, 0, Width("one"), 0);
  Frame frame = area.Paint();
  CHECK(Filled(frame, yellow).size() == 1);
  // The light letters of the dark theme.
  CHECK(Runs(frame).front().color == ReadableOn(yellow, kDarkTheme.text));
  CHECK(Runs(frame).back().color == kDarkTheme.text);

  color.set(ThemeColor::kAccent);
  CHECK(Filled(area.Paint(), kDarkTheme.accent).size() == 1);
  // A translucent one counts as what it shows on the Box.
  color.set(Color{1, 1, 1, 0.5F});
  CHECK(Filled(area.Paint(), Color{0.5F, 0.5F, 0.5F}).size() == 1);
}

TEST_CASE("a translucent color of a SelectionArea shows the fill of the theme below it") {
  Area area(Box({.fill = ThemeColor::kAccent},
                SelectionArea({.color = Color{1, 1, 1, 0.5F}}, Line("one two"))));
  area.Drag(0, 0, Width("one"), 0);
  CHECK(Filled(area.Paint(), Mix(kLightTheme.accent, {1, 1, 1}, 0.5F)).size() == 1);
}

TEST_CASE("a fill below a selected row does not count on it") {
  const Theme accent = OnAccent(kDarkTheme);
  Frame frame;
  frame.scale = 1;
  const Themes themes{.window = kDarkTheme};
  Painter painter(frame, {.width = 100, .height = 100}, themes, {});
  const ThemedColor white(Color{1, 1, 1});
  {
    const OnFill paper(painter, white, std::nullopt);
    CHECK(painter.fill() == Color{1, 1, 1});
    painter.set_on_accent(true);
    CHECK_FALSE(painter.fill());
    {
      const OnFill inner(painter, ThemedColor(Color{}), std::nullopt);
      CHECK(painter.fill() == Color{});
    }
    CHECK_FALSE(painter.fill());
    CHECK(painter.theme() == accent);
    painter.set_on_accent(false);
    CHECK(painter.fill() == Color{1, 1, 1});
  }
  CHECK_FALSE(painter.fill());
}

TEST_CASE("a selection over parts of several colors changes only those that need it") {
  const Color white{1, 1, 1};
  const Color ink{0.1F, 0.1F, 0.1F};
  Area area(
    Box({.fill = white},
        RichText(std::vector<TextPart>{{.text = "aa", .color = white, .strikethrough = true},
                                       {.text = "bb", .color = ink},
                                       {.text = "cc", .color = white}},
                 {.text = {.selectable = true}})));
  area.window->root.set_theme(kDarkTheme);
  area.Drag(Width("a"), 0, Width("aabbcc"), 0);
  const Frame frame = area.Paint();
  const Color changed = ReadableOn(SelectionOn(kDarkTheme, white), white);
  std::vector<Color> colors;
  for (const GlyphRun& run : Runs(frame)) {
    colors.push_back(run.color);
  }
  CHECK(colors == std::vector{white, changed, ink, changed});
  CHECK(Filled(frame, changed).size() == 1);  // The line through the second "a".
}

TEST_CASE("the ellipsis of a text that is selected lies on the selection") {
  Area area(
    Box({.width = 60.0F}, Text("one two three four", {.max_lines = 1, .selectable = true})));
  area.Press(1, 0);
  area.Release(1, 0);
  Down(*area.window, Key::kA, kControl);
  float right = 0;
  for (const Rect& rect : Filled(area.Paint(), kLightTheme.selection)) {
    right = std::max(right, rect.x + rect.width);
  }
  const std::vector<GlyphRun> runs = Runs(area.Paint());
  REQUIRE(runs.size() == 2);
  CHECK(right >= runs[1].origin.x + (Width("\u2026") / 2));
}

TEST_CASE("a fill of the theme or none leaves the selection to the theme") {
  for (const std::optional<Prop<ThemedColor>>& fill :
       {std::optional<Prop<ThemedColor>>(), std::optional<Prop<ThemedColor>>(ThemeColor::kCard)}) {
    // The inner Box covers the paper.
    Area area(Box({.fill = Color{1, 1, 1}},
                  Box({.fill = ThemeColor::kBackground}, Box({.fill = fill}, Line("one two")))));
    area.window->root.set_theme(kDarkTheme);
    area.Drag(0, 0, Width("one"), 0);
    CHECK(Filled(area.Paint(), kDarkTheme.selection).size() == 1);
  }
}

TEST_CASE("a drag selects over several texts, in both directions") {
  Area area(Lines());
  const float one = Width("alpha o") - Width("o");
  const float gamma = Width("gamma");
  CHECK(area.Drag(one, 0, gamma, 2) == "one\nbeta two\ngamma");
  CHECK(area.Shown() == 3);
  CHECK(area.Copied() == "one\nbeta two\ngamma");
  CHECK(area.Drag(gamma, 2, one, 0) == "one\nbeta two\ngamma");
  // Back in the text where it started, and only a part of the way back.
  area.Press(one, 0);
  area.Move(gamma, 2);
  area.Move(Width("beta"), 1);
  area.Paint();
  area.Release(Width("beta"), 1);
  CHECK(area.window->host.primary == "one\nbeta");
  CHECK(area.Shown() == 2);
  CHECK(area.Drag(0, 0, Width("alpha"), 0) == "alpha");
  CHECK(area.Shown() == 1);
}

TEST_CASE("a click takes the selection of all texts away, and one with Shift moves its end") {
  Area area(Lines());
  area.Drag(0, 0, Width("beta"), 1);
  area.Press(Width("gamma"), 2, 1, kShift);
  area.Release(Width("gamma"), 2);
  CHECK(area.Copied() == "alpha one\nbeta two\ngamma");
  area.Press(4, 1);
  area.Release(4, 1);
  CHECK(area.Shown() == 0);
  CHECK(area.Copied().empty());
}

TEST_CASE("a drag by words takes whole words in each text") {
  Area area(Lines());
  const float in_one = Width("alpha on");
  const float in_beta = Width("be");
  CHECK(area.Drag(in_one, 0, in_beta, 1, 2) == "one\nbeta");
  CHECK(area.Drag(in_beta, 1, in_one, 0, 2) == "one\nbeta");
  CHECK(area.Drag(in_beta, 1, in_one, 0, 3) == "alpha one\nbeta two");
}

TEST_CASE("the keys select on into the next text and back") {
  Area area(Lines());
  area.Press(Width("alpha on"), 0);
  area.Release(Width("alpha on"), 0);
  TestWindow& window = *area.window;
  Down(window, Key::kRight, kShift);
  CHECK(area.Copied() == "e");
  Down(window, Key::kRight, kShift);
  CHECK(area.Copied() == "e\n");
  Down(window, Key::kRight, {.shift = true, .control = true});
  CHECK(area.Copied() == "e\nbeta");
  Down(window, Key::kLeft, {.shift = true, .control = true});
  Down(window, Key::kLeft, kShift);
  CHECK(area.Copied() == "e");
  Down(window, Key::kA, kControl);
  CHECK(area.Copied() == "alpha one\nbeta two\ngamma three");
  CHECK(area.Shown() >= 3);
}

TEST_CASE("the selection is only shown with the focus, wherever that is in the area") {
  Area area(Column({}, Lines(), Button({.label = "other"})));
  area.Drag(0, 0, Width("beta"), 1);
  CHECK(area.Shown() == 2);
  area.window->root.OnFocusChange(false);
  CHECK(area.Shown() == 0);
  area.window->root.OnFocusChange(true);
  CHECK(area.Shown() == 2);
  Down(*area.window, Key::kTab);
  CHECK(area.Shown() == 0);
}

TEST_CASE("the menu keeps a selection that is pressed, and one beside it starts anew") {
  Area area(Lines());
  area.Drag(0, 0, Width("beta"), 1);
  Send(*area.window, PointerAction::kPress, 4, Area::Row(0), PointerButton::kSecondary);
  CHECK(area.window->host.popups.size() == 1);
  CHECK(area.Shown() == 2);
  area.window->root.OnPopupClosed();
  Send(*area.window, PointerAction::kPress, 4, Area::Row(2), PointerButton::kSecondary);
  CHECK(area.Shown() == 0);
}

TEST_CASE("a text that changes only ends a selection that it is in") {
  const Signal<std::string> first("one");
  const Signal<std::string> last("three");
  Area area(SelectionArea(Column({}, Line(first), Line("two"), Line(last))));
  area.Drag(0, 0, Width("two"), 1);
  last.set("3");
  CHECK(area.Shown() == 2);
  CHECK(area.Copied() == "one\ntwo");
  first.set("1");
  CHECK(area.Shown() == 0);
  CHECK(area.Copied().empty());
}

TEST_CASE("texts that come and go in a selection") {
  const Signal<std::vector<std::string>> texts(std::vector<std::string>{"a", "b", "c"});
  Area area(SelectionArea(For(
    texts, [](const std::string& text) { return text; },
    [](const Signal<std::string>& text) { return Line(text); })));
  area.Drag(0, 0, 20, 2);
  CHECK(area.Copied() == "a\nb\nc");
  // One between the ends joins the selection, and may leave it.
  texts.set({"a", "new", "b", "c"});
  CHECK(area.Shown() == 4);
  CHECK(area.Copied() == "a\nnew\nb\nc");
  texts.set({"a", "c"});
  CHECK(area.Shown() == 2);
  texts.set({"a", "b"});
  CHECK(area.Shown() == 0);
}

TEST_CASE("a text that goes during a drag over it ends the drag") {
  const Signal<bool> there(true);
  Area area(SelectionArea(Column({}, If(there, [] { return Line("one"); }), Line("two"))));
  area.Press(0, 0);
  area.Move(20, 1);
  there.set(false);
  CHECK(area.Shown() == 0);
  area.Move(4, 0);
  area.Release(4, 0);
  CHECK(area.Shown() == 0);
}

TEST_CASE("other texts and areas are left out") {
  Area area(SelectionArea(
    Column({}, Line("one"), Text("label"), SelectionArea(Line("inner")), Line("two"))));
  CHECK(area.Drag(0, 0, 100, 3) == "one\ntwo");
  CHECK(area.Drag(0, 2, 100, 3) == "inner");
}

TEST_CASE("cells beside each other are chosen by the place along the line") {
  Area area(SelectionArea(Row({.gap = 20}, Line("left"), Line("right"))));
  CHECK(area.Drag(0, 0, Width("left") + 2, 0) == "left");
  CHECK(area.Drag(0, 0, 190, 0) == "left\nright");
}

TEST_CASE(
  "a drag past the edge of a view scrolls to texts further down, and rests without frames") {
  std::vector<int> items(30);
  for (int i = 0; i < 30; ++i) {
    items[static_cast<size_t>(i)] = i;
  }
  std::unique_ptr<Widget> made =
    Scroll(SelectionArea(For(
             items, [](int item) { return item; },
             [](const Signal<int>& item) { return Line(std::to_string(item.get())); })))
      .Take();
  const Widget* const view = made.get();
  Area area(Element(std::move(made)));
  TestWindow& window = *area.window;
  area.Press(0, 0);
  Send(window, PointerAction::kMove, 20, 50);
  area.Paint();
  const int invalidations = window.host.invalidations;
  area.Paint();
  CHECK(window.host.invalidations == invalidations);

  Send(window, PointerAction::kMove, 20, 130);
  for (int i = 0; i < 100; ++i) {
    window.host.now += std::chrono::milliseconds(50);
    area.Paint();
  }
  CHECK(view->scroll_offset().y > 200);
  Release(window, 20, 130);
  CHECK(window.host.primary.starts_with("0\n1\n2\n"));
  CHECK(window.host.primary.ends_with("\n28\n29"));
}

TEST_CASE("a drag scrolls a view in the area, and then the one around it") {
  std::vector<int> items(30);
  for (int i = 0; i < 30; ++i) {
    items[static_cast<size_t>(i)] = i;
  }
  const auto lines = [&] {
    return For(
      items, [](int item) { return item; },
      [](const Signal<int>& item) { return Line(std::to_string(item.get())); });
  };
  std::unique_ptr<Widget> made = Scroll(lines()).Take();
  const Widget* const inner = made.get();
  std::unique_ptr<Widget> outer_made =
    Scroll(SelectionArea(Column({}, Box({.height = 60}, Element(std::move(made))), lines())))
      .Take();
  const Widget* const outer = outer_made.get();
  Area area(Element(std::move(outer_made)));
  TestWindow& window = *area.window;
  area.Press(0, 0);
  Send(window, PointerAction::kMove, 20, 130);
  area.Paint();
  window.host.now += std::chrono::milliseconds(50);
  area.Paint();
  CHECK(inner->scroll_offset().y > 0);
  CHECK(outer->scroll_offset().y == 0);
  for (int i = 0; i < 200; ++i) {
    window.host.now += std::chrono::milliseconds(50);
    area.Paint();
  }
  CHECK(outer->scroll_offset().y > 200);
  Release(window, 20, 130);
  CHECK(window.host.primary.ends_with("\n28\n29"));
}

TEST_CASE("a text that is scrolled away is not taken for the one that is seen there") {
  std::vector<int> items(30);
  for (int i = 0; i < 30; ++i) {
    items[static_cast<size_t>(i)] = i;
  }
  const float height = 2 * LineHeight();
  Area area(SelectionArea(
    Column({},
           Box({.height = height}, Scroll(For(
                                     items, [](int item) { return item; },
                                     [](const Signal<int>&) { return Line("inside"); }))),
           Line("below one"))));
  CHECK(area.Drag(4, 2, 4, 2, 2) == "below");
  CHECK(area.Drag(0, 2, Width("below"), 2) == "below");
}

TEST_CASE("a selection in a ListView never has a gap") {
  std::vector<int> items(60);
  for (int i = 0; i < 60; ++i) {
    items[static_cast<size_t>(i)] = i;
  }
  const Signal<std::vector<int>> rows(items);
  std::unique_ptr<Widget> made =
    ListView(
      rows, [](int item) { return item; },
      [](const Signal<int>& item) { return Line(std::to_string(item.Peek())); })
      .Take();
  Area area(SelectionArea(Element(std::move(made))));
  TestWindow& window = *area.window;
  const auto drag = [&](bool wheel) {
    window.host.primary.clear();
    Press(window, 0, 4);
    Send(window, PointerAction::kMove, 30, 130);
    for (int i = 0; i < 100; ++i) {
      window.host.now += std::chrono::milliseconds(50);
      if (wheel) {
        window.root.OnScroll({.position = {.x = 30, .y = 50}, .delta = {.y = 40}});
      }
      area.Paint();
    }
    Release(window, 30, 130);
    return window.host.primary;
  };
  const std::string held = drag(false);
  CHECK(held.contains("\n1\n2"));
  CHECK(!held.contains("\n59"));
  CHECK(drag(true).empty());

  // Nor with rows between that were never selected.
  const auto wheel = [&](float delta) {
    window.root.OnScroll({.position = {.x = 30, .y = 50}, .delta = {.y = delta}});
    area.Paint();
  };
  wheel(-5000);
  Press(window, 0, 4);
  Release(window, 0, 4);
  wheel(600);
  area.Press(150, 4, 1, kShift);
  area.Release(150, 4);
  CHECK(area.Copied().empty());
  // A new one works.
  area.Press(0, 1);
  area.Release(0, 1);
  area.Press(150, 3, 1, kShift);
  area.Release(150, 3);
  CHECK(std::ranges::count(area.Copied(), '\n') == 2);
  wheel(-5000);
  Press(window, 0, 4);
  wheel(600);
  area.Move(150, 4);
  area.Paint();
  area.Release(150, 4);
  CHECK(area.Copied().empty());
}

TEST_CASE("a ListView may lose the row that is dragged on") {
  const Signal<std::vector<int>> rows(std::vector<int>{0, 1, 2, 3, 4, 5});
  Area area(SelectionArea(ListView(
    rows, [](int item) { return item; },
    [](const Signal<int>& item) { return Line(std::to_string(item.Peek())); })));
  area.Press(0, 1);
  area.Move(20, 3);
  area.Paint();
  rows.set({0});
  area.Paint();
  area.Move(20, 0);
  area.Release(20, 0);
  CHECK(area.Shown() == 0);
  CHECK(area.Copied().empty());
}

TEST_CASE("Shift with a click keeps the word that a double click has selected") {
  Area area(SelectionArea(Column({}, Line("alpha one two"), Line("next"))));
  const float in_one = Width("alpha on");
  area.Press(in_one, 0, 2);
  area.Release(in_one, 0);
  area.Press(190, 0, 1, kShift);
  area.Release(190, 0);
  CHECK(area.Copied() == "one two");
}

TEST_CASE("a pressed text that changes ends the drag for the next selection too") {
  const Signal<std::string> pressed("two");
  Area area(SelectionArea(Column({}, Line("zero"), Line("one"), Line(pressed), Line("three"))));
  area.Press(4, 1);
  area.Release(4, 1);
  area.Press(4, 2, 1, kShift);
  area.Move(0, 0);
  pressed.set("changed");
  area.Paint();
  area.Release(0, 0);
  area.Press(4, 3);
  area.Paint();
  area.Release(4, 3);
  CHECK(area.Shown() == 0);
}

TEST_CASE("a selection that is gone during a drag no longer scrolls") {
  const Signal<std::string> first("0");
  std::vector<int> items(30);
  for (int i = 0; i < 30; ++i) {
    items[static_cast<size_t>(i)] = i;
  }
  std::unique_ptr<Widget> made =
    Scroll(SelectionArea(For(
             items, [](int item) { return item; },
             [first](const Signal<int>& item) {
               return item.Peek() == 0 ? Line(first) : Line(std::to_string(item.Peek()));
             })))
      .Take();
  const Widget* const view = made.get();
  Area area(Element(std::move(made)));
  area.Press(0, 1);
  area.Move(0, 0);
  first.set("new");
  Send(*area.window, PointerAction::kMove, 20, 130);
  for (int i = 0; i < 10; ++i) {
    area.window->host.now += std::chrono::milliseconds(50);
    area.Paint();
  }
  CHECK(view->scroll_offset().y == 0);
}

TEST_CASE("a point on the edge between two texts belongs to the second") {
  Area area(Lines());
  const float edge = LineHeight();
  for (const PointerAction action : {PointerAction::kPress, PointerAction::kRelease}) {
    area.window->root.OnPointer({.action = action,
                                 .position = {.x = 4, .y = edge},
                                 .button = PointerButton::kPrimary,
                                 .clicks = 2});
  }
  CHECK(area.Copied() == "beta");
}

}  // namespace
}  // namespace mimikit
