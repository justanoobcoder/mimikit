#include <algorithm>
#include <chrono>
#include <cmath>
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

TEST_CASE("what runs over the edge of a text is drawn, and marked where it is selected") {
  const std::string text = "one two three four five six seven eight nine ten";
  TestWindow window(Column({}, Text(text, {.wrap = TextWrap::kNone, .selectable = true})));
  window.root.OnFocusChange(true);
  CHECK(Runs(window.Paint(100)).size() == 1);
  Press(window, 1, Row(0));
  Release(window, 1, Row(0));
  Down(window, Key::kA, {.control = true});
  const std::vector<Rect> marked = Filled(window.Paint(100), kLightTheme.selection);
  REQUIRE(marked.size() == 1);
  CHECK(marked[0].width == std::round(Width(text)));
}

TEST_CASE("text that reaches out of its place is drawn as long as a part of it is in view") {
  const auto drawn = [](Element element) {
    TestWindow window(Column({.align = Align::kStart}, std::move(element)));
    return Runs(window.Paint(200, 100)).size();
  };
  // Nothing is left of the width of the first, and of the height of the last.
  CHECK(drawn(Text("ab", {.indent = -Width("ab") / 2})) == 1);
  CHECK(drawn(Box({.width = 0}, Text("hello", {.wrap = TextWrap::kNone}))) == 1);
  CHECK(drawn(Text("hello", {.line_height = LineHeight::Pixels(0)})) == 1);

  TestWindow scrolled(Scroll(
    Row({}, Box({.width = 50}, Text("one two three four five six", {.wrap = TextWrap::kNone})),
        Box({.width = 900}, Text(""))),
    {.horizontal = true}));
  scrolled.Paint(100, 100);
  scrolled.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.x = 80}});
  const std::vector<GlyphRun> runs = Runs(scrolled.Paint(100, 100));
  REQUIRE(runs.size() == 1);
  CHECK(runs[0].origin.x == -80);
}

TEST_CASE("centered text is drawn and selected where it is") {
  TestWindow window(Column({}, Text("Hello", {.align = TextAlign::kCenter, .selectable = true})));
  window.root.OnFocusChange(true);
  const float left = (200 - Width("Hello")) / 2;
  CHECK(Runs(window.Paint()).at(0).origin.x == doctest::Approx(left));
  Press(window, left + Width("He"), Row(0));
  Send(window, PointerAction::kMove, 199, Row(0));
  Release(window, 199, Row(0));
  CHECK(window.host.primary == "llo");
  CHECK(Filled(window.Paint(), kLightTheme.selection).at(0).x ==
        doctest::Approx(left + Width("He")).epsilon(0.05));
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
  CHECK(shown.Selection().size() == 5);  // With the two line breaks.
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

TEST_CASE("two clicks past the end of a wrapped line select nothing of the next line") {
  Shown shown("aaaa bbbb cccc", 0, Width("aaaa bbbb") + 1);
  shown.Press(shown.width_ - 0.5F, Row(0), 2);
  shown.Release(shown.width_ - 0.5F, Row(0));
  // Here the space that ends the line, as what is between two words counts as one, too.
  CHECK(shown.window->host.primary.find('c') == std::string::npos);
  CHECK(!shown.window->host.primary.empty());
}

TEST_CASE("two clicks on either half of the last letter of a word select the word") {
  Shown shown("Hello a world");
  const auto pick = [&shown](float x) {
    shown.window->host.primary.clear();
    shown.Press(x, Row(0), 2);
    shown.Release(x, Row(0));
    return shown.window->host.primary;
  };
  CHECK(pick(Width("Hell") + 1) == "Hello");
  CHECK(pick(Width("Hello") - 1) == "Hello");
  CHECK(pick(Width("Hello a") - Width("a") + 1) == "a");
  CHECK(pick(Width("Hello a") - 1) == "a");
}

TEST_CASE("a drag ends where the button went up, but not where the pointer left") {
  Shown shown("Hello world");
  shown.Press(0, Row(0));
  shown.Move(Width("He"), Row(0));
  shown.Release(Width("Hello"), Row(0));
  CHECK(shown.window->host.primary == "Hello");

  shown.Press(0, Row(0));
  shown.Move(Width("He"), Row(0));
  shown.window->root.OnPointer({.action = PointerAction::kLeave});
  CHECK(shown.window->host.primary == "He");
}

TEST_CASE("a click that shakes selects nothing") {
  Shown shown("Hello world");
  shown.window->host.primary = "before";
  // From one side of the middle of a letter to the other.
  const float middle = Width("H") / 2;
  shown.Press(middle - 0.5F, Row(0));
  shown.Move(middle + 0.5F, Row(0));
  CHECK(shown.Selection().empty());
  shown.Release(middle + 0.5F, Row(0));
  CHECK(shown.window->host.primary == "before");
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
  CHECK(shown.Selection().size() == 2);  // With that of the ellipsis.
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

const KeyModifiers kControl{.control = true};

// Selects "Hello" of "Hello world", which then has the focus.
void SelectHello(Shown& shown) {
  shown.Drag({.x = 0, .y = Row(0)}, {.x = Width("Hello"), .y = Row(0)});
}

TEST_CASE("Ctrl+C copies the selection and Ctrl+A selects all") {
  Shown shown("Hello world");
  TestWindow& window = *shown.window;
  SelectHello(shown);
  Down(window, Key::kC, kControl);
  CHECK(window.host.clipboard == "Hello");
  Down(window, Key::kA, kControl);
  CHECK(window.host.primary == "Hello world");
  Down(window, Key::kC, kControl);
  CHECK(window.host.clipboard == "Hello world");
}

TEST_CASE("Ctrl+A takes what max_lines hides") {
  const std::string text = "alpha beta gamma delta";
  Shown shown(text, 1, Width("alpha beta"));
  shown.Press(1, Row(0));
  shown.Release(1, Row(0));
  Down(*shown.window, Key::kA, kControl);
  Down(*shown.window, Key::kC, kControl);
  CHECK(shown.window->host.clipboard == text);
  CHECK(shown.Selection().size() == 2);  // With that of the ellipsis.
}

TEST_CASE("Shift and the arrows extend the selection, by words with Ctrl") {
  Shown shown("Hello world");
  TestWindow& window = *shown.window;
  SelectHello(shown);
  Down(window, Key::kRight, {.shift = true});
  CHECK(window.host.primary == "Hello ");
  Down(window, Key::kRight, {.shift = true, .control = true});
  CHECK(window.host.primary == "Hello world");
  Down(window, Key::kLeft, {.shift = true, .control = true});
  CHECK(window.host.primary == "Hello ");
  Down(window, Key::kLeft, {.shift = true});
  CHECK(window.host.primary == "Hello");
}

TEST_CASE("the keys that selectable text does not use go to the shortcuts") {
  std::string pressed;
  const auto shortcut = [&pressed](const std::string& key, bool control) {
    return WindowShortcut{.keys = {.control = control, .key = key},
                          .on_press = [&pressed, key] { pressed += key; }};
  };
  Shown shown("Hello world");
  TestWindow& window = *shown.window;
  window.root.set_shortcuts({shortcut("c", true), shortcut("a", false), shortcut("Enter", false)});
  shown.Press(1, Row(0));
  shown.Release(1, Row(0));
  // Nothing is selected, so there is nothing to copy.
  window.root.OnKey({.key = Key::kC, .modifiers = kControl, .symbol = "c"});
  window.root.OnKey({.key = Key::kUnknown, .text = "a", .symbol = "a"});
  window.root.OnKey({.key = Key::kEnter});
  CHECK(pressed == "caEnter");
  CHECK(window.host.clipboard.empty());
  for (const Key key : {Key::kLeft, Key::kRight, Key::kEscape, Key::kDown}) {
    CHECK(!shown.widget->OnKey({.key = key}));
  }
}

// Shows the menu that `window` asked for last in a window of its own, takes the item that `downs`
// presses of the Down key lead to, and has `window` know that the menu is gone.
void Choose(TestWindow& window, int downs) {
  REQUIRE(!window.host.popups.empty());
  TestPopup& opened = window.host.popups.back();
  TestWindow menu(std::move(opened.content));
  menu.root.set_popup();
  menu.root.OnFocusChange(true);
  menu.Paint(opened.size.width, opened.size.height);
  for (int i = 0; i < downs; ++i) {
    Down(menu, Key::kDown);
  }
  Down(menu, Key::kEnter);
}

void RightPress(Shown& shown, float x) {
  Send(*shown.window, PointerAction::kPress, x, Row(0), PointerButton::kSecondary);
}

TEST_CASE("the context menu copies, and keeps a selection that was pressed") {
  Shown shown("Hello world");
  SelectHello(shown);
  RightPress(shown, Width("He"));
  shown.window->root.OnFocusChange(false);  // The popup has it now.
  CHECK(!shown.Selection().empty());
  Choose(*shown.window, 1);
  CHECK(shown.window->host.clipboard == "Hello");
}

TEST_CASE("the context menu selects all") {
  Shown shown("Hello world");
  SelectHello(shown);
  RightPress(shown, Width("He"));
  Choose(*shown.window, 2);
  CHECK(shown.window->host.primary == "Hello world");
}

TEST_CASE("a context menu outside of the selection drops it, and then cannot copy") {
  Shown shown("Hello world");
  SelectHello(shown);
  RightPress(shown, Width("Hello wor"));
  CHECK(shown.Selection().empty());
  // The first item that can be taken is Select all.
  Choose(*shown.window, 1);
  CHECK(shown.window->host.clipboard.empty());
  CHECK(shown.window->host.primary == "Hello world");
}

TEST_CASE("the Menu key opens the menu of the text") {
  Shown shown("Hello world");
  SelectHello(shown);
  Down(*shown.window, Key::kMenu);
  Choose(*shown.window, 1);
  CHECK(shown.window->host.clipboard == "Hello");
}

TEST_CASE("the menu of the text comes instead of that of a ContextMenu around it") {
  std::string chosen;
  TestWindow window(ContextMenu(Text("Hello", {.selectable = true}), [&chosen] {
    return std::vector<MenuItem>{{.label = "Own", .on_click = [&chosen] { chosen = "Own"; }}};
  }));
  window.root.OnFocusChange(true);
  window.Paint();
  Send(window, PointerAction::kPress, 5, Row(0), PointerButton::kSecondary);
  Choose(window, 1);
  CHECK(chosen.empty());
  CHECK(window.host.primary == "Hello");
}

// A window of 100 high that scrolls 30 lines, "00" to "29".
struct Scrolled {
  Scrolled() {
    std::string text = "00";
    for (int i = 1; i < 30; ++i) {
      text += '\n' + std::string(i < 10 ? "0" : "") + std::to_string(i);
    }
    std::unique_ptr<Widget> made = Scroll(Text(std::move(text), {.selectable = true})).Take();
    view = made.get();
    window.emplace(Element(std::move(made)));
    window->root.OnFocusChange(true);
    window->Paint();
  }

  // Paints a frame after each of `count` steps of time.
  void Run(int count) {
    for (int i = 0; i < count; ++i) {
      window->host.now += std::chrono::milliseconds(50);
      window->Paint();
    }
  }

  Widget* view = nullptr;
  std::optional<TestWindow> window;
};

TEST_CASE("a drag along the first or last line in view does not scroll a Scroll") {
  Scrolled scrolled;
  TestWindow& window = *scrolled.window;
  Press(window, 1, 95);
  Send(window, PointerAction::kMove, 20, 95);
  scrolled.Run(10);
  CHECK(scrolled.view->scroll_offset().y == 0);
  Send(window, PointerAction::kMove, 20, 101);
  scrolled.Run(3);
  const float down = scrolled.view->scroll_offset().y;
  CHECK(down > 0);
  Send(window, PointerAction::kMove, 20, 1);
  scrolled.Run(10);
  CHECK(scrolled.view->scroll_offset().y == down);
  Send(window, PointerAction::kMove, 20, -1);
  scrolled.Run(3);
  CHECK(scrolled.view->scroll_offset().y < down);
}

TEST_CASE("a drag scrolls faster the further past the edge the pointer is") {
  const auto scrolled_to = [](float y) {
    Scrolled scrolled;
    Press(*scrolled.window, 1, Row(0));
    Send(*scrolled.window, PointerAction::kMove, 20, y);
    scrolled.Run(3);
    return scrolled.view->scroll_offset().y;
  };
  CHECK(scrolled_to(160) > 2 * scrolled_to(102));
}

TEST_CASE("a drag held past the edge of a Scroll scrolls it and selects on") {
  Scrolled scrolled;
  TestWindow& window = *scrolled.window;
  Press(window, 1, Row(0));
  Send(window, PointerAction::kMove, 150, 120);
  scrolled.Run(3);
  const float first = scrolled.view->scroll_offset().y;
  CHECK(first > 0);
  scrolled.Run(100);
  CHECK(scrolled.view->scroll_offset().y > first);
  Release(window, 150, 120);
  CHECK(window.host.primary.ends_with("28\n29"));
  scrolled.Run(1);
  const int invalidations = window.host.invalidations;
  scrolled.Run(5);
  CHECK(window.host.invalidations == invalidations);
  CHECK(window.host.wakeups.empty());
}

TEST_CASE("a drag at the edge of the window scrolls a view that ends there") {
  // As the pointer cannot leave a window that fills the screen.
  Scrolled scrolled;
  Press(*scrolled.window, 1, 95);
  Send(*scrolled.window, PointerAction::kMove, 20, 99.5F);
  scrolled.Run(3);
  const float down = scrolled.view->scroll_offset().y;
  CHECK(down > 0);
  Send(*scrolled.window, PointerAction::kMove, 20, 0);
  scrolled.Run(3);
  CHECK(scrolled.view->scroll_offset().y < down);
}

// A window of 200 by 100 with a line that is far wider, and scrolls to the side.
struct Wide {
  Wide() {
    std::unique_ptr<Widget> made =
      Scroll(Text(std::string(100, 'm'), {.selectable = true}), {.horizontal = true}).Take();
    view = made.get();
    window.emplace(Element(std::move(made)));
    window->root.OnFocusChange(true);
    window->Paint();
  }

  Widget* view = nullptr;
  std::optional<TestWindow> window;
};

TEST_CASE("a drag past the side of a Scroll scrolls it there and back") {
  Wide wide;
  TestWindow& window = *wide.window;
  const auto run = [&window] {
    for (int i = 0; i < 100; ++i) {
      window.host.now += std::chrono::milliseconds(50);
      window.Paint();
    }
  };
  Press(window, 1, 5);
  Send(window, PointerAction::kMove, 300, 5);
  run();
  CHECK(wide.view->scroll_offset().x == doctest::Approx(Width(std::string(100, 'm')) - 200));
  CHECK(wide.view->scroll_offset().y == 0);
  const int invalidations = window.host.invalidations;
  run();
  CHECK(window.host.invalidations == invalidations);
  Send(window, PointerAction::kMove, -300, 5);
  run();
  CHECK(wide.view->scroll_offset().x == 0);
}

TEST_CASE("Shift with an arrow scrolls to the end that it moves") {
  Wide wide;
  TestWindow& window = *wide.window;
  Press(window, 1, 5);
  Release(window, 1, 5);
  for (int i = 0; i < 40; ++i) {
    Down(window, Key::kRight, {.shift = true});
  }
  window.Paint();
  const float cursor = Width(std::string(40, 'm')) - wide.view->scroll_offset().x;
  CHECK(cursor > 0);
  CHECK(cursor <= 201);
}

TEST_CASE("a press that rests at the edge of a Scroll does not scroll it") {
  Scrolled scrolled;
  Press(*scrolled.window, 1, 99);
  Send(*scrolled.window, PointerAction::kMove, 2, 99);
  scrolled.Run(10);
  CHECK(scrolled.view->scroll_offset().y == 0);
}

TEST_CASE("a selected line break and empty lines are highlighted") {
  Shown shown("a\n\nb");
  shown.Press(1, Row(0));
  shown.Release(1, Row(0));
  Down(*shown.window, Key::kA, kControl);
  const std::vector<Rect> rects = shown.Selection();
  // "a", its line break, that of the empty line and "b".
  REQUIRE(rects.size() == 4);
  CHECK(rects[1].x == doctest::Approx(Width("a")).epsilon(0.05));
  CHECK(rects[2].x == 0);
  CHECK(rects[2].width > 0);
  CHECK(rects[2].y > rects[1].y);
}

TEST_CASE("the highlight stays within the text, past which spaces hang") {
  for (const std::string word : {"aaaa", "\u05D0\u05D0\u05D0\u05D0"}) {
    CAPTURE(word);
    const float width = Width(word) + 2;
    std::string text = word;
    text.append("          ").append(word).append("\n").append(word);
    Shown shown(text, 0, width);
    shown.Press(1, Row(0));
    shown.Release(1, Row(0));
    Down(*shown.window, Key::kA, kControl);
    const std::vector<Rect> rects = shown.Selection();
    CHECK(!rects.empty());
    for (const Rect& rect : rects) {
      CHECK(rect.x >= 0);
      CHECK(rect.width > 0);
      CHECK(rect.x + rect.width <= width + 0.5F);
    }
  }
}

TEST_CASE("the Menu key opens the menu at the line of the cursor") {
  Scrolled scrolled;
  TestWindow& window = *scrolled.window;
  Press(window, 1, Row(1));
  Send(window, PointerAction::kMove, Width("0"), Row(2));
  Release(window, Width("0"), Row(2));
  Down(window, Key::kMenu);
  REQUIRE(window.host.popups.size() == 1);
  const Rect anchor = window.host.popups[0].anchor;
  CHECK(anchor.x == doctest::Approx(Width("0")).epsilon(0.05));
  CHECK(anchor.y == doctest::Approx(2 * LineHeight()));
  CHECK(anchor.height == doctest::Approx(LineHeight()));
}

TEST_CASE("the Menu key opens the menu in view when the cursor of the selection is not") {
  Scrolled scrolled;
  TestWindow& window = *scrolled.window;
  Press(window, 1, Row(1));
  Release(window, 1, Row(1));
  Down(window, Key::kA, {.control = true});
  Down(window, Key::kMenu);
  REQUIRE(window.host.popups.size() == 1);
  const Rect anchor = window.host.popups[0].anchor;
  CHECK(anchor.y >= 0);
  CHECK(anchor.y + anchor.height <= 100);
}

TEST_CASE("only the selected lines in view are highlighted") {
  Scrolled scrolled;
  TestWindow& window = *scrolled.window;
  Press(window, 1, Row(0));
  Release(window, 1, Row(0));
  Down(window, Key::kA, kControl);
  const auto in_view = static_cast<size_t>(std::ceil(100 / LineHeight()));
  // Each line has its letters and its line break.
  CHECK(Filled(window.Paint(), kLightTheme.selection).size() <= 2 * in_view);
  // Also after the view moved, where other lines are in it.
  window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 200}});
  const size_t after = Filled(window.Paint(), kLightTheme.selection).size();
  CHECK(after > 0);
  CHECK(after <= 2 * (in_view + 1));
}

TEST_CASE("selectable text can go away during a drag and with its menu open") {
  Signal<bool> shown{true};
  TestWindow window(Column({}, If(shown, [] { return Text("Hello", {.selectable = true}); })));
  window.root.OnFocusChange(true);
  window.Paint();

  Press(window, 1, Row(0));
  Send(window, PointerAction::kMove, Width("He"), Row(0));
  shown.set(false);
  window.Paint();
  Send(window, PointerAction::kMove, Width("Hel"), Row(0));
  Release(window, Width("Hel"), Row(0));
  window.Paint();
  // The press ended as the text went, with what was selected then.
  CHECK(window.host.primary == "He");

  shown.set(true);
  window.Paint();
  Send(window, PointerAction::kPress, 1, Row(0), PointerButton::kSecondary);
  REQUIRE(window.host.popups.size() == 1);
  shown.set(false);
  window.Paint();
  CHECK(window.host.popups_closed == 1);
  CHECK(window.host.clipboard.empty());
}

TEST_CASE("a new text with the menu open leaves nothing to copy") {
  Signal<std::string> text{"Hello world"};
  Shown shown{text};
  SelectHello(shown);
  RightPress(shown, Width("He"));
  text.set("Bye");
  shown.Paint();
  Choose(*shown.window, 1);
  CHECK(shown.window->host.clipboard.empty());
}

TEST_CASE("Tab in a popup passes over selectable text") {
  Log log;
  TestWindow window(
    Column({}, Text("Hello", {.selectable = true}), Element(std::make_unique<Control>(&log, "x"))));
  window.root.set_popup();
  window.root.OnFocusChange(true);
  window.Paint();
  log.clear();
  Down(window, Key::kDown);
  CHECK(log == Log{"x key"});
  Press(window, 1, Row(0));
  Release(window, 1, Row(0));
  log.clear();
  Down(window, Key::kTab);
  CHECK(log == Log{"x ring"});
}

TEST_CASE("a dialog with only selectable text has no focus until a press, and closes by Escape") {
  Signal<bool> open{false};
  TestWindow window(
    Column({}, Dialog({.open = open}, [] { return Text("Hello", {.selectable = true}); })));
  window.root.OnFocusChange(true);
  window.Paint(400, 300);
  open.set(true);
  window.Paint(400, 300);
  Down(window, Key::kA, kControl);
  CHECK(window.host.primary.empty());
  Down(window, Key::kTab);
  Down(window, Key::kA, kControl);
  CHECK(window.host.primary.empty());
  Down(window, Key::kEscape);
  CHECK(!open.Peek());
}

TEST_CASE("a right press on selectable text in a list row opens its menu, not the row's") {
  Signal<std::optional<int>> selected{std::nullopt};
  bool asked = false;
  TestWindow window(ListView(
    std::vector<int>{1, 2}, [](int item) { return item; },
    [&asked](const Signal<int>& /*item*/) {
      return ContextMenu(Text("Hello", {.selectable = true}), [&asked] {
        asked = true;
        return std::vector<MenuItem>{{.label = "Own"}};
      });
    },
    {.selected = selected}));
  window.root.OnFocusChange(true);
  window.Paint();
  Send(window, PointerAction::kPress, 5, 5, PointerButton::kSecondary);
  CHECK(window.host.popups.size() == 1);
  CHECK(!asked);
  CHECK(!selected.Peek().has_value());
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
