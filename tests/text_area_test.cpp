#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "core/input.hpp"
#include "core/text_input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "text/text_layout.hpp"
#include "ui/style.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

using std::chrono::milliseconds;

// The text starts here in an area that is the first child of a Column at the top left.
constexpr float kLeft = style::kFieldPaddingX;
constexpr float kTop = style::kFieldPaddingY;

float AreaHeight(int rows) {
  return TextSize(std::string(static_cast<size_t>(rows - 1), '\n')).height +
         (2 * style::kFieldPaddingY);
}

// The middle of a line of an area that is not scrolled.
float Row(int line) { return kTop + (LineHeight() * (static_cast<float>(line) + 0.5F)); }

// "0" to `count` - 1, one on each line.
std::string Numbers(int count) {
  std::string text;
  for (int i = 0; i < count; ++i) {
    text += (i == 0 ? "" : "\n") + std::to_string(i);
  }
  return text;
}

// An area at the top of a window 200 by 200, above a widget that takes the focus.
struct AreaWindow {
  explicit AreaWindow(TextAreaOptions options, bool broken = false)
      : window(Column({}, TextArea(std::move(options)),
                      Element(std::make_unique<Control>(&log, "other"))),
               broken) {
    window.root.OnFocusChange(true);
    Paint();
  }

  Frame Paint() { return window.Paint(200, 200); }

  const TextInputClient& client() const {
    REQUIRE(window.host.text_input != nullptr);
    return *window.host.text_input;
  }
  TextSelection selection() const { return client().selection(); }
  size_t cursor() const { return selection().cursor; }
  Rect caret() const { return client().GetCaretRect(); }

  void Click(float x, float y, int clicks = 1, KeyModifiers modifiers = {}) {
    window.root.OnPointer({.action = PointerAction::kPress,
                           .position = {.x = x, .y = y},
                           .button = PointerButton::kPrimary,
                           .modifiers = modifiers,
                           .clicks = clicks});
    Release(window, x, y);
  }
  // By Tab, which keeps the caret, at the end of the text at first.
  void Focus() { Down(window, mimikit::Key::kTab); }
  void Key(mimikit::Key key, KeyModifiers modifiers = {}) { Down(window, key, modifiers); }
  void Ctrl(mimikit::Key key) { Down(window, key, {.control = true}); }
  void Type(const std::string& text) {
    window.root.OnKey({.key = mimikit::Key::kUnknown, .text = text});
  }
  void Compose(const std::string& preedit, std::optional<TextRange> cursor) {
    window.root.OnTextInput({.preedit = preedit, .preedit_cursor = cursor});
  }
  void Wheel(float delta) {
    window.root.OnScroll({.position = {.x = 50, .y = 20}, .delta = {.y = delta}});
    Paint();
  }
  Log log;
  TestWindow window;
};

TEST_CASE("an area is as high as its rows, and stretches in a Column") {
  for (const int rows : {0, 1, 4, 7}) {
    AreaWindow area({.rows = rows});
    const Frame frame = area.Paint();
    const Rect field = Filled(frame, kLightTheme.field).at(0);
    CHECK(field.height == doctest::Approx(AreaHeight(std::max(rows, 1))).epsilon(0.02));
    CHECK(field.width == 200);
  }
}

TEST_CASE("Enter starts a new line, and Tab moves the focus") {
  const Signal<std::string> value{std::string()};
  AreaWindow area({.value = value});
  area.Focus();
  area.Type("Tiếng");
  area.Key(Key::kEnter);
  area.window.root.OnKey({.key = Key::kEnter, .repeated = true});
  area.Key(Key::kEnter, {.shift = true});
  area.Type("Việt");
  CHECK(value.Peek() == "Tiếng\n\n\nViệt");
  area.log.clear();
  area.Key(Key::kTab);
  CHECK(area.log == Log{"other ring"});
  CHECK(value.Peek() == "Tiếng\n\n\nViệt");
}

TEST_CASE("Tab indents in an area that asks for it, and moves the focus with Ctrl") {
  const Signal<std::string> value{std::string("a\nb")};
  AreaWindow area({.value = value, .tab_indents = true});
  area.Focus();
  area.log.clear();
  area.Key(Key::kHome);
  area.Key(Key::kTab);
  CHECK(value.Peek() == "a\n    b");
  CHECK(area.cursor() == value.Peek().size() - 1);
  area.Key(Key::kTab, {.shift = true});
  CHECK(value.Peek() == "a\nb");
  area.Ctrl(Key::kA);
  area.Key(Key::kTab);
  CHECK(value.Peek() == "    a\n    b");
  area.Ctrl(Key::kZ);
  CHECK(value.Peek() == "a\nb");
  CHECK(area.log.empty());
  area.Ctrl(Key::kTab);
  CHECK(area.log == Log{"other ring"});
  // The next widget does not take Tab, so that brings the focus back.
  area.Key(Key::kTab);
  REQUIRE(area.window.host.text_input != nullptr);
  area.log.clear();
  area.Key(Key::kTab, {.shift = true, .control = true});
  CHECK(area.log == Log{"other ring"});
  CHECK(value.Peek() == "a\nb");
}

TEST_CASE("A held Tab that brings the focus to an area does not indent it") {
  const Signal<std::string> value{std::string("a")};
  AreaWindow area({.value = value, .tab_indents = true});
  area.Focus();
  const KeyEvent repeated{.key = Key::kTab, .repeated = true};
  area.window.root.OnKey(repeated);
  CHECK(value.Peek() == "a");
  // The next press is one of its own, and repeats as such.
  area.Key(Key::kTab);
  CHECK(value.Peek() == "a   ");
  area.window.root.OnKey(repeated);
  CHECK(value.Peek() == "a       ");
}

TEST_CASE("Keys that the area does not use go to what is around it") {
  Log log;
  auto around = std::make_unique<Control>(&log, "around");
  around->Append(TextArea({}).Take());
  TestWindow window(Element(std::move(around)));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 20, 10);
  Release(window, 20, 10);
  REQUIRE(window.host.text_input != nullptr);
  const std::vector<KeyEvent> unused{
    {.key = Key::kEnter, .modifiers = {.control = true}},
    {.key = Key::kEnter, .modifiers = {.super = true}},
    {.key = Key::kEscape},
    {.key = Key::kUp, .modifiers = {.control = true}},
    {.key = Key::kLeft, .modifiers = {.alt = true}},
    {.key = Key::kUp, .pressed = false},
  };
  for (const KeyEvent& event : unused) {
    log.clear();
    window.root.OnKey(event);
    CHECK(log == Log{"around key"});
  }
  log.clear();
  for (const Key key :
       {Key::kUp, Key::kDown, Key::kPageUp, Key::kPageDown, Key::kHome, Key::kEnd, Key::kEnter}) {
    Down(window, key);
  }
  CHECK(log.empty());
}

TEST_CASE("Edits set the value, and a set value changes the text") {
  const Signal<std::string> value{std::string("a\r\nb\tc")};
  AreaWindow area({.value = value});
  area.Focus();
  CHECK(area.client().text() == "a\nb c");
  CHECK(value.Peek() == "a\r\nb\tc");
  area.window.host.changes.clear();
  area.Type("d");
  CHECK(value.Peek() == "a\nb cd");
  CHECK(area.window.host.changes == std::vector{TextChangeCause::kOther});
  area.window.host.changes.clear();
  value.set("xin\nchào");
  CHECK(area.client().text() == "xin\nchào");
  CHECK(area.cursor() == std::string("xin\nchào").size());
  CHECK(area.window.host.changes == std::vector{TextChangeCause::kOther});
  area.window.host.changes.clear();
  value.set("xin\nchào");
  value.set("xin\r\nchào");
  CHECK(area.window.host.changes.empty());
  area.window.root.OnTextInput({.commit = "!\n"});
  CHECK(value.Peek() == "xin\nchào!\n");
}

TEST_CASE("Undo goes past what an effect of the app makes of the text") {
  const Signal<std::string> value{std::string()};
  const Effect limit([value] {
    if (value.get().size() > 3) {
      value.set(value.Peek().substr(0, 3));
    }
  });
  AreaWindow area({.value = value});
  area.Focus();
  for (const char* key : {"a", "\n", "b", "c"}) {
    area.Type(key);
  }
  CHECK(value.Peek() == "a\nb");
  area.Ctrl(Key::kZ);
  CHECK(value.Peek() == "a\n");
}

TEST_CASE("Up and Down move by the lines as they are wrapped, and keep their x") {
  // The second paragraph wraps after "mmmmmmmmm ".
  const std::string first = "abcdefgh";
  const std::string text = first + "\n\nmmmmmmmmm mmmmm\nxy";
  AreaWindow area({.value = Signal<std::string>(text), .rows = 8});
  area.Focus();
  area.Ctrl(Key::kHome);
  for (int i = 0; i < 5; ++i) {
    area.Key(Key::kRight);
  }
  const float x = area.caret().x;
  CHECK(x == doctest::Approx(kLeft + Width("abcde")));
  area.Key(Key::kDown);
  CHECK(area.cursor() == first.size() + 1);  // The empty line.
  area.Key(Key::kDown);
  const float y = area.caret().y;
  CHECK(area.caret().x == doctest::Approx(x).epsilon(0.2));
  area.Key(Key::kDown);
  CHECK(area.caret().y == doctest::Approx(y + LineHeight()));
  area.Key(Key::kDown);
  CHECK(area.cursor() == text.size());  // The end of the short line.
  area.Key(Key::kDown);
  CHECK(area.cursor() == text.size());
  for (int i = 0; i < 4; ++i) {
    area.Key(Key::kUp);
  }
  CHECK(area.cursor() == 5);
  area.Key(Key::kUp);
  CHECK(area.cursor() == 0);
  area.Key(Key::kDown);
  area.Key(Key::kDown);
  CHECK(area.caret().x == doctest::Approx(x).epsilon(0.2));

  // Another move forgets where they started.
  area.Key(Key::kUp);
  area.Key(Key::kUp);
  area.Key(Key::kLeft);
  area.Key(Key::kDown);
  area.Key(Key::kDown);
  CHECK(area.caret().x < x - 10);
}

TEST_CASE("Home and End go to the ends of the wrapped line, with Ctrl to those of the text") {
  const std::string head = "mmmmmmmmm";
  const std::string text = "a\n" + head + " mmmmm\nb";
  AreaWindow area({.value = Signal<std::string>(text), .rows = 8});
  area.Focus();
  area.Ctrl(Key::kHome);
  area.Key(Key::kDown);
  area.Key(Key::kEnd);
  CHECK(area.cursor() == 2 + head.size());  // Before the space that hangs.
  CHECK(area.caret().y == doctest::Approx(kTop + LineHeight()));
  area.Key(Key::kEnd);
  CHECK(area.cursor() == 2 + head.size());
  area.Key(Key::kHome);
  CHECK(area.cursor() == 2);
  area.Key(Key::kDown);
  CHECK(area.cursor() == 2 + head.size() + 1);
  area.Key(Key::kEnd, {.shift = true});
  CHECK(area.selection() ==
        TextSelection{.cursor = text.size() - 2, .anchor = 2 + head.size() + 1});
  area.Key(Key::kEnd, {.shift = true, .control = true});
  CHECK(area.cursor() == text.size());
  area.Key(Key::kHome, {.control = true});
  CHECK(area.selection() == TextSelection{.cursor = 0, .anchor = 0});
}

TEST_CASE("A word that is broken has two places for the caret where the line wraps") {
  const std::string text(40, 'm');
  AreaWindow area({.value = Signal<std::string>(text), .rows = 8});
  area.Focus();
  area.Ctrl(Key::kHome);
  area.Key(Key::kEnd);
  const size_t wrap = area.cursor();
  REQUIRE(wrap > 5);
  REQUIRE(wrap < 20);
  // Upstream: at the end of the first line.
  CHECK(area.caret().y == doctest::Approx(kTop));
  CHECK(area.caret().x == doctest::Approx(kLeft + Width(std::string(wrap, 'm'))));
  CHECK(Carets(area.Paint()).at(0).y == doctest::Approx(kTop).epsilon(0.2));
  // The same offset, downstream, is a change that is told.
  area.window.host.changes.clear();
  area.Click(kLeft, Row(1));
  CHECK(area.cursor() == wrap);
  CHECK(area.caret().y == doctest::Approx(kTop + LineHeight()));
  CHECK(area.window.host.changes == std::vector{TextChangeCause::kOther});
  // A click right of the line stays on it.
  area.Click(199, Row(0));
  CHECK(area.cursor() == wrap);
  CHECK(area.caret().y == doctest::Approx(kTop));
  // Up and Down from there stay on their lines.
  area.Key(Key::kDown);
  CHECK(area.cursor() == 2 * wrap);
  CHECK(area.caret().y == doctest::Approx(kTop + LineHeight()));
  // Losing the focus moves nothing.
  area.window.root.OnFocusChange(false);
  CHECK(area.caret().y == doctest::Approx(kTop + LineHeight()));
}

TEST_CASE("Page Up and Page Down move by the height of the view") {
  AreaWindow area({.value = Signal<std::string>(Numbers(30)), .rows = 4});
  area.Focus();
  area.Ctrl(Key::kHome);
  area.Key(Key::kRight);
  area.Key(Key::kPageDown);
  CHECK(area.client().text().substr(0, area.cursor()) == Numbers(4) + "\n4");
  // The caret stays where it was in the view.
  area.Paint();
  CHECK(area.caret().y == doctest::Approx(kTop));
  area.Key(Key::kPageDown, {.shift = true});
  CHECK(area.selection().anchor == (Numbers(4) + "\n4").size());
  CHECK(area.cursor() == (Numbers(8) + "\n8").size());
  area.Key(Key::kPageUp);
  area.Key(Key::kPageUp);
  CHECK(area.cursor() == 1);
  area.Key(Key::kPageUp);
  CHECK(area.cursor() == 0);
  for (int i = 0; i < 10; ++i) {
    area.Key(Key::kPageDown);
  }
  CHECK(area.cursor() == area.client().text().size());
}

TEST_CASE("The view follows the caret after an edit or a move, and not otherwise") {
  const Signal<std::string> value{Numbers(20)};
  AreaWindow area({.value = value, .rows = 4});
  const float bottom = kTop + (3 * LineHeight());
  area.Focus();
  area.Paint();
  CHECK(area.caret().y == doctest::Approx(bottom));
  area.Wheel(-1000);
  // Out of view: the caret is kept in the area.
  CHECK(area.caret().y == doctest::Approx(AreaHeight(4) - 1));
  area.Paint();
  CHECK(area.caret().y == doctest::Approx(AreaHeight(4) - 1));
  area.Type("x");
  area.Paint();
  CHECK(area.caret().y == doctest::Approx(bottom));
  area.Wheel(-1000);
  area.Key(Key::kRight);  // Nothing to move.
  area.Paint();
  CHECK(area.caret().y == doctest::Approx(bottom));
  // What the app sets does not scroll.
  area.Wheel(-1000);
  area.window.Paint(200, 200);
  value.set(Numbers(21));
  const Frame frame = area.Paint();
  CHECK(Runs(frame).at(0).origin.y < AreaHeight(1));
  CHECK(area.caret().y == doctest::Approx(AreaHeight(4) - 1));
}

TEST_CASE("The view follows the caret that an app moves while it answers an edit") {
  const Signal<std::string> value{Numbers(3)};
  const TextInputClient* client = nullptr;
  const Effect pad([value, &client] {
    if (value.get().ends_with('!')) {
      // The platform may ask where the caret is before the app has answered.
      client->GetCaretRect();
      value.set(value.Peek() + "\n\n\n\n\n");
    }
  });
  AreaWindow area({.value = value, .rows = 4});
  area.Focus();
  client = &area.client();
  area.window.root.OnTextInput({.commit = "!"});
  area.Paint();
  CHECK(area.caret().y == doctest::Approx(kTop + (3 * LineHeight())));
}

TEST_CASE("Only the lines in view are painted") {
  AreaWindow area({.value = Signal<std::string>(Numbers(1000)), .rows = 4});
  CHECK(Runs(area.Paint()).size() < 20);
}

TEST_CASE("The wheel and the touchpad scroll, and hand on to what is around at the ends") {
  TestWindow window(
    Scroll(Column({}, TextArea({.value = Signal<std::string>(Numbers(20)), .rows = 4}),
                  Probed(10, 400).element)));
  window.Paint();
  const auto first = [&window] { return Runs(window.Paint()).at(0).origin.y; };
  const float top = first();
  window.root.OnScroll({.position = {.x = 50, .y = 20}, .delta = {.y = LineHeight() * 2}});
  CHECK(first() < top);
  // To the end of the area, and then the Scroll moves.
  window.root.OnScroll({.position = {.x = 50, .y = 20}, .delta = {.y = 1000}});
  window.Paint();
  CHECK(Filled(window.Paint(), kLightTheme.field).at(0).y == 0);
  window.root.OnScroll({.position = {.x = 50, .y = 20}, .delta = {.y = 30}});
  CHECK(Filled(window.Paint(), kLightTheme.field).at(0).y == -30);
}

TEST_CASE("The scrollbar can be dragged, and takes neither the caret nor the focus") {
  AreaWindow area(
    {.value = Signal<std::string>(Numbers(40)), .rows = 4, .scrollbar = ScrollbarMode::kAlways});
  area.Focus();
  area.Ctrl(Key::kHome);
  area.Paint();
  const float x = 195;
  Send(area.window, PointerAction::kMove, 50, 10);
  CHECK(area.window.host.cursors.back() == CursorShape::kText);
  Send(area.window, PointerAction::kMove, x, 10);
  area.Paint();
  CHECK(area.window.host.cursors.back() == CursorShape::kDefault);
  Press(area.window, x, 5);
  Send(area.window, PointerAction::kMove, x, 500);
  Release(area.window, x, 500);
  CHECK(area.cursor() == 0);
  const Frame frame = area.Paint();
  CHECK(area.caret().y == doctest::Approx(0));
  CHECK(Runs(frame).back().origin.y < AreaHeight(4));
  // A press beside it pages.
  Send(area.window, PointerAction::kMove, x, 5);
  Press(area.window, x, 5);
  Release(area.window, x, 5);
  CHECK(area.cursor() == 0);
}

TEST_CASE("After a resize the first line in view stays, or the caret if it was in view") {
  std::string text;
  for (int i = 0; i < 30; ++i) {
    text += std::to_string(i) + " mmmm mmmm mmmm\n";
  }
  TestWindow window(Column({}, Grow(TextArea({.value = Signal<std::string>(text)}))));
  window.root.OnFocusChange(true);
  window.Paint(400, 100);
  Down(window, Key::kTab);
  Down(window, Key::kHome, {.control = true});
  window.Paint(400, 100);
  // Scrolled to the line "10", with the caret out of view.
  window.root.OnScroll({.position = {.x = 50, .y = 20}, .delta = {.y = 10 * LineHeight()}});
  const auto first_glyphs = [](const Frame& frame) {
    for (const GlyphRun& run : Runs(frame)) {
      if (run.origin.y > kTop) {
        return (run.glyphs.at(0).id * 1000) + run.glyphs.at(1).id;
      }
    }
    return 0U;
  };
  const auto before = first_glyphs(window.Paint(400, 100));
  // Narrower, every line wraps.
  CHECK(first_glyphs(window.Paint(100, 100)) == before);
  CHECK(first_glyphs(window.Paint(400, 100)) == before);

  // A caret in view stays there.
  Down(window, Key::kEnd, {.control = true});
  window.Paint(400, 200);
  window.Paint(400, 60);
  CHECK(window.host.text_input->GetCaretRect().y ==
        doctest::Approx(60 - style::kFieldPaddingY - LineHeight()));
}

TEST_CASE("An area without the focus shows the same lines after a resize") {
  TestWindow window(Column({}, Grow(TextArea({.value = Signal<std::string>(Numbers(8))}))));
  window.root.OnFocusChange(true);
  const float first = Runs(window.Paint(200, 200)).at(0).origin.y;
  // The caret, which nobody sees, is at the end of the text.
  CHECK(Runs(window.Paint(200, 80)).at(0).origin.y == first);
}

TEST_CASE("A resize keeps the caret in view also while another window has the focus") {
  TestWindow window(Column({}, Grow(TextArea({.value = Signal<std::string>(Numbers(8))}))));
  window.root.OnFocusChange(true);
  window.Paint(200, 200);
  Down(window, Key::kTab);
  window.Paint(200, 200);
  window.root.OnFocusChange(false);
  window.Paint(200, 80);
  window.root.OnFocusChange(true);
  REQUIRE(window.host.text_input != nullptr);
  CHECK(window.host.text_input->GetCaretRect().y ==
        doctest::Approx(80 - style::kFieldPaddingY - LineHeight()));
}

TEST_CASE("The pointer places the caret and selects, also across lines") {
  const std::string text = "một hai ba\nbốn năm";
  AreaWindow area({.value = Signal<std::string>(text)});
  const size_t second = std::string("một hai ba\n").size();
  area.Click(kLeft + Width("một h") + 1, Row(0));
  CHECK(area.cursor() == std::string("một h").size());
  CHECK(area.window.host.cursors.back() == CursorShape::kText);
  area.Click(kLeft + Width("bố") + 1, Row(1), 1, {.shift = true});
  CHECK(area.selection() == TextSelection{.cursor = second + std::string("bố").size(),
                                          .anchor = std::string("một h").size()});
  area.Click(kLeft + Width("bốn n"), Row(1), 2);
  CHECK(area.client().text().substr(area.selection().anchor,
                                    area.cursor() - area.selection().anchor) == "năm");
  area.Click(kLeft + 1, Row(0), 3);
  CHECK(area.selection() == TextSelection{.cursor = second - 1, .anchor = 0});
  // The line break is in a selection of both lines, and shown.
  area.Ctrl(Key::kA);
  const std::vector<Rect> spans = Filled(area.Paint(), kLightTheme.selection);
  CHECK(spans.size() == 3);

  // On the padding, the nearest text.
  area.Click(1, 1);
  CHECK(area.cursor() == 0);
  area.Click(199, AreaHeight(4) - 1);
  CHECK(area.cursor() == text.size());

  Press(area.window, kLeft, Row(0));
  Send(area.window, PointerAction::kMove, 190, Row(1));
  CHECK(area.selection() == TextSelection{.cursor = text.size(), .anchor = 0});
  Release(area.window, 190, Row(1));
  Send(area.window, PointerAction::kMove, kLeft, Row(0));
  CHECK(area.cursor() == text.size());
}

TEST_CASE("A drag at the edge of the window scrolls an area that ends there") {
  // As the pointer cannot leave a window that fills the screen.
  TestWindow window(
    TextArea({.value = Signal<std::string>(Numbers(40)), .scrollbar = ScrollbarMode::kHidden}));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 20, 50);
  Send(window, PointerAction::kMove, 20, 99.5F);
  window.Paint();
  const size_t cursor = window.host.text_input->selection().cursor;
  window.host.now += milliseconds(100);
  window.Paint();
  CHECK(window.host.text_input->selection().cursor > cursor);
}

TEST_CASE("A drag past the top or bottom scrolls on by time, until the end or the release") {
  AreaWindow area({.value = Signal<std::string>(Numbers(40)), .rows = 4});
  area.Focus();
  area.Ctrl(Key::kHome);
  area.Paint();
  Press(area.window, kLeft, Row(0));
  const float below = AreaHeight(4) + 20;
  Send(area.window, PointerAction::kMove, kLeft, below);
  const size_t first = area.cursor();
  // The last line in view, and no further without time.
  CHECK(area.client().text().substr(0, first) == "0\n1\n2\n");
  Send(area.window, PointerAction::kMove, kLeft + 1, below);
  CHECK(area.cursor() == first);
  area.window.host.invalidations = 0;
  area.Paint();  // Starts the clock.
  CHECK(area.window.host.invalidations == 1);
  area.window.host.now += milliseconds(100);
  area.Paint();
  const size_t next = area.cursor();
  CHECK(next > first);
  // The pointer rests, and it goes on.
  for (int i = 0; i < 100; ++i) {
    area.window.host.now += milliseconds(100);
    area.Paint();
  }
  CHECK(area.selection() == TextSelection{.cursor = area.client().text().find("39"), .anchor = 0});
  area.window.host.invalidations = 0;
  area.Paint();
  area.Paint();
  CHECK(area.window.host.invalidations == 0);

  // And back up, until the release.
  Send(area.window, PointerAction::kMove, kLeft, -20);
  area.Paint();
  area.window.host.now += milliseconds(100);
  area.Paint();
  const size_t up = area.cursor();
  Release(area.window, kLeft, -20);
  area.window.host.now += milliseconds(100);
  area.Paint();
  area.window.host.invalidations = 0;
  area.window.host.now += milliseconds(100);
  area.Paint();
  CHECK(area.cursor() == up);
  CHECK(area.window.host.invalidations == 0);
}

TEST_CASE("Tab keeps the caret and the selection, as a FocusHandle does") {
  const FocusHandle focus;
  AreaWindow area({.value = Signal<std::string>("ab\ncd"), .focus = focus});
  area.Click(kLeft, Row(0));
  area.Key(Key::kRight, {.shift = true});
  area.Key(Key::kTab);
  CHECK(Filled(area.Paint(), kLightTheme.selection).empty());
  CHECK(Carets(area.Paint()).empty());
  focus.Focus();
  CHECK(area.selection() == TextSelection{.cursor = 1, .anchor = 0});
  CHECK(Carets(area.Paint()).size() == 1);
}

TEST_CASE("The caret of an area that is higher than the Scroll around it is revealed") {
  const FocusHandle focus;
  TestWindow window(
    Scroll(Column({}, Probed(10, 300).element,
                  TextArea({.value = Signal<std::string>(Numbers(20)), .focus = focus, .rows = 20}),
                  Probed(10, 300).element)));
  window.root.OnFocusChange(true);
  window.Paint();
  focus.Focus();
  window.Paint();
  window.Paint();
  REQUIRE(window.host.text_input != nullptr);
  const auto in_view = [&window] {
    const Rect caret = window.host.text_input->GetCaretRect();
    return caret.y >= -0.5F && caret.y + caret.height <= 100.5F;
  };
  CHECK(in_view());  // At the end of the text, far below the top of the area.
  Down(window, Key::kHome, {.control = true});
  window.Paint();
  CHECK(in_view());
  window.root.OnTextInput({.commit = "x"});
  window.Paint();
  CHECK(in_view());
}

TEST_CASE("An area that fits the Scroll around it is revealed whole") {
  TestWindow window(
    Scroll(Column({}, Probed(10, 300).element, TextArea({.rows = 2}), Probed(10, 300).element)));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  const Frame frame = window.Paint();
  const Rect field = Filled(frame, kLightTheme.field).at(0);
  CHECK(field.y + field.height == doctest::Approx(100).epsilon(0.02));
}

TEST_CASE("The preedit is underlined on each line it covers, with the caret it asks for") {
  const Signal<std::string> value{std::string("ab")};
  AreaWindow area({.value = value});
  area.Focus();
  area.Key(Key::kLeft);
  area.Compose("xyz", TextRange{.begin = 1, .end = 1});
  CHECK(value.Peek() == "ab");
  CHECK(area.caret().x == doctest::Approx(kLeft + Width("ax")));
  Frame frame = area.Paint();
  REQUIRE(Underlines(frame).size() == 1);
  CHECK(Underlines(frame)[0].x == doctest::Approx(kLeft + Width("a")).epsilon(0.05));
  CHECK(Carets(frame).size() == 1);

  area.Compose("xyz", TextRange{.begin = 0, .end = 2});
  frame = area.Paint();
  CHECK(Filled(frame, kLightTheme.selection).size() == 1);
  CHECK(Carets(frame).empty());

  // Long enough to wrap, with the cursor on the second line, before a Paint.
  const std::string long_preedit = "mmmmmmm mmmmmmm";
  area.Compose(long_preedit, TextRange{.begin = long_preedit.size(), .end = long_preedit.size()});
  CHECK(area.caret().y == doctest::Approx(kTop + LineHeight()));
  frame = area.Paint();
  CHECK(Underlines(frame).size() == 2);
  CHECK(Carets(frame).at(0).y == doctest::Approx(kTop + LineHeight()).epsilon(0.2));
  area.window.root.OnTextInput({.commit = "chào"});
  CHECK(value.Peek() == "achàob");
}

TEST_CASE("Vietnamese is composed and corrected across lines") {
  const Signal<std::string> value{std::string("lã")};
  AreaWindow area({.value = value});
  area.Focus();
  area.Key(Key::kEnter);
  area.window.root.OnTextInput({.commit = "c"});
  area.window.root.OnTextInput({.commit = "ha"});
  area.window.root.OnTextInput({.delete_before = 1, .commit = "à"});
  CHECK(value.Peek() == "lã\nchà");
  // Deleting goes across the line break, in bytes.
  area.window.root.OnTextInput({.delete_before = std::string("ã\nchà").size(), .commit = "á"});
  CHECK(value.Peek() == "lá");
  // The correction is undone with its word, and so is what it deleted.
  area.Ctrl(Key::kZ);
  CHECK(value.Peek() == "lã\n");
  area.Ctrl(Key::kZ);
  CHECK(value.Peek() == "lã");
}

TEST_CASE("A composition ends as text at a click, a move and a loss of the focus") {
  const Signal<std::string> value{std::string("ab\ncd")};
  AreaWindow area({.value = value});
  area.Focus();
  area.Compose("e", std::nullopt);
  SUBCASE("a click") { area.Click(kLeft, Row(0)); }
  SUBCASE("Up") { area.Key(Key::kUp); }
  SUBCASE("End") { area.Key(Key::kEnd); }
  SUBCASE("the window") { area.window.root.OnFocusChange(false); }
  SUBCASE("the input method") { area.window.root.OnTextInputLost(); }
  CHECK(value.Peek() == "ab\ncde");
}

TEST_CASE("A preedit that wraps moves what is after it down, and a click there finds its place") {
  const Signal<std::string> value{std::string("ab\ncd")};
  AreaWindow area({.value = value});
  area.Focus();
  area.Key(Key::kUp);
  REQUIRE(area.cursor() == 2);
  const std::string preedit = " mmmmmmm mmmmmmm";
  area.Compose(preedit, TextRange{.begin = preedit.size(), .end = preedit.size()});
  // The popup of the input method goes to the second line at once, before a Paint.
  CHECK(area.caret().y == doctest::Approx(kTop + LineHeight()));
  area.Paint();
  // "cd" is on the third line now. The click ends the composition, which moves nothing.
  area.Click(kLeft + Width("c"), Row(2));
  CHECK(value.Peek() == "ab" + preedit + "\ncd");
  CHECK(area.cursor() == value.Peek().size() - 1);
  area.window.root.OnTextInput({.commit = "đ"});
  CHECK(value.Peek() == "ab" + preedit + "\ncđd");
}

TEST_CASE("A composition at the end of a full view scrolls as it wraps") {
  const Signal<std::string> value{Numbers(4)};
  AreaWindow area({.value = value});
  area.Focus();
  const float before = area.caret().y;
  const std::string preedit = " mmmmmmm mmmmmmm";
  area.Compose(preedit, TextRange{.begin = preedit.size(), .end = preedit.size()});
  CHECK(area.caret().y == doctest::Approx(before));
  // Taking it back leaves no empty room below the text.
  area.Compose("", std::nullopt);
  CHECK(area.caret().y == doctest::Approx(before));
  CHECK(value.Peek() == Numbers(4));
}

TEST_CASE("The clipboard keeps the lines, and the menu is that of a field") {
  const Signal<std::string> value{std::string("a\nb")};
  AreaWindow area({.value = value});
  area.Focus();
  area.Ctrl(Key::kA);
  area.Ctrl(Key::kC);
  CHECK(area.window.host.clipboard == "a\nb");
  area.Ctrl(Key::kX);
  CHECK(value.Peek().empty());
  area.Ctrl(Key::kV);
  area.window.root.OnPaste("một\r\nhai");
  CHECK(value.Peek() == "một\nhai");
  area.Key(Key::kMenu);
  REQUIRE(area.window.host.popups.size() == 1);
  // Beside the caret.
  CHECK(area.window.host.popups[0].anchor.y == doctest::Approx(kTop + LineHeight()).epsilon(0.1));
}

TEST_CASE("A disabled area follows its value, scrolls, and takes no input") {
  const Signal<std::string> value{Numbers(20)};
  const Signal<bool> disabled(true);
  AreaWindow area({.value = value, .disabled = disabled});
  area.Click(50, 20);
  CHECK(area.window.host.text_input == nullptr);
  const Frame frame = area.Paint();
  CHECK(Runs(frame).at(0).color == kLightTheme.disabled_text);
  CHECK(Filled(frame, kLightTheme.button_disabled).size() == 1);
  Send(area.window, PointerAction::kMove, 50, 20);
  CHECK(area.window.host.cursors.empty());  // Still the arrow.
  area.Wheel(50);
  CHECK(Runs(area.Paint()).at(0).origin.y != Runs(frame)[0].origin.y);
  value.set("x");
  CHECK(Runs(area.Paint()).size() == 1);
}

TEST_CASE("The placeholder wraps, and goes away with what is typed") {
  AreaWindow area({.placeholder = std::string("Your note, longer than one line of this area")});
  Frame frame = area.Paint();
  CHECK(Runs(frame).size() >= 2);
  CHECK(Runs(frame).at(0).color == kLightTheme.placeholder);
  area.Focus();
  area.Compose("a", std::nullopt);
  frame = area.Paint();
  CHECK(Runs(frame).size() == 1);
  CHECK(Runs(frame)[0].color == kLightTheme.text);
}

TEST_CASE("A settled area asks for no frame") {
  AreaWindow area({.value = Signal<std::string>(Numbers(20)), .scrollbar = ScrollbarMode::kAlways});
  area.Focus();
  area.Paint();
  area.Paint();
  area.window.host.invalidations = 0;
  area.window.host.changes.clear();
  area.window.host.wakeups.clear();
  area.Key(Key::kRight);
  area.window.root.OnTextInput({});
  area.window.root.OnTextInputLost();
  area.window.root.OnPaste("");
  area.Paint();
  area.window.host.invalidations = 0;
  area.Paint();
  CHECK(area.window.host.invalidations == 0);
  CHECK(area.window.host.wakeups.empty());
  CHECK(area.window.host.changes.empty());
}

TEST_CASE("An area without a frame is its rows of text, with no padding") {
  AreaWindow area({.value = Signal<std::string>("ab\ncd"), .rows = 2, .frame = FieldFrame::kNone});
  area.Focus();
  area.Ctrl(Key::kHome);
  const Frame frame = area.Paint();
  CHECK(Filled(frame, kLightTheme.field).empty());
  CHECK(Carets(frame).size() == 1);
  CHECK(Runs(frame).at(0).origin.x == 0);
  CHECK(area.caret() == Rect{.x = 0, .y = 0, .width = style::kCaretWidth, .height = LineHeight()});
  area.Click(Width("c") + 1, LineHeight() * 1.5F);
  CHECK(area.cursor() == 4);
  // The widget below starts where the rows end.
  Press(area.window, 1, (2 * LineHeight()) + 1);
  CHECK(area.window.host.text_input == nullptr);
}

TEST_CASE("an area with its frame on focus has only a background without it") {
  AreaWindow area({.placeholder = "Notes", .rows = 2, .frame = FieldFrame::kOnFocus});
  CHECK(Filled(area.Paint(), kLightTheme.bare_field).size() == 1);
  CHECK(Runs(area.Paint()).at(0).color == kLightTheme.bare_placeholder);
  Send(area.window, PointerAction::kMove, 50, 20);
  CHECK(Filled(area.Paint(), kLightTheme.bare_field_hovered).size() == 1);
  area.Focus();
  CHECK(Filled(area.Paint(), kLightTheme.field).size() == 1);
  CHECK(Runs(area.Paint()).at(0).color == kLightTheme.placeholder);
}

TEST_CASE("The indicator of an area without a frame has room beside the text") {
  const std::string text(100, 'm');
  const auto right_of_text = [](const AreaWindow& area) { return area.caret().x; };
  const Signal<ScrollbarMode> mode{ScrollbarMode::kAlways};
  AreaWindow area(
    {.value = Signal<std::string>(text), .rows = 2, .scrollbar = mode, .frame = FieldFrame::kNone});
  area.Focus();
  area.Ctrl(Key::kHome);
  area.Key(Key::kEnd);
  constexpr float kStrip = style::kScrollbarGrabWidth;
  CHECK(right_of_text(area) < 200 - kStrip);
  const size_t with_bar = area.cursor();
  // Hidden, the text has all of the width, and the caret stays inside of it.
  mode.set(ScrollbarMode::kHidden);
  area.Paint();
  area.Key(Key::kHome);
  area.Key(Key::kEnd);
  CHECK(area.cursor() >= with_bar);
  CHECK(right_of_text(area) <= 200 - style::kCaretWidth);
}

TEST_CASE("An area without a window or a font does not crash") {
  Element element = TextArea({.value = Signal<std::string>("a\nb")});
  const std::unique_ptr<Widget> widget = std::move(element).Take();
  CHECK(widget->text_input()->GetCaretRect().width == 0);

  AreaWindow area({.value = Signal<std::string>("a\nb")}, true);
  CHECK(area.window.host.errors == std::vector<std::string>{"no fonts"});
  area.Focus();
  for (const Key key : {Key::kUp, Key::kDown, Key::kPageDown, Key::kHome, Key::kEnd}) {
    area.Key(key);
  }
  area.Type("c");
  area.Click(50, 10, 2);
  area.Paint();
  CHECK(area.client().text().size() == 4);
}

TEST_CASE(
  "A key does not act on the layout of a text that was replaced without room to lay it out") {
  const Signal<std::string> value{std::string(200, 'm')};
  TestWindow window(Column({}, Grow(TextArea({.value = value})), Probed(10, 50).element));
  window.root.OnFocusChange(true);
  window.Paint(200, 200);
  Down(window, Key::kTab);
  Down(window, Key::kHome, {.control = true});
  window.Paint(200, 200);
  window.Paint(200, 50);  // No height is left for the area.
  value.set("a");
  Down(window, Key::kEnd);
  Down(window, Key::kDown);
  window.Paint(200, 50);
  window.Paint(200, 200);
  Down(window, Key::kEnd);
  CHECK(window.host.text_input->selection().cursor == 1);
}

TEST_CASE("The caret of an area under a pixel high still has a size") {
  TestWindow window(
    Column({}, Grow(TextArea({.value = Signal<std::string>("a")})), Probed(10, 50).element));
  window.root.OnFocusChange(true);
  window.Paint(200, 200);
  Down(window, Key::kTab);
  window.Paint(200, 50.5F);
  const Rect caret = window.host.text_input->GetCaretRect();
  CHECK(caret.y == 0);
  CHECK(caret.height >= 0.5F);
}

TEST_CASE("The first focus shows the edge of an area nearest to a caret that is out of view") {
  // A dialog or popup focuses without scrolling the area to the caret, at the end of the text.
  const Signal<bool> open{true};
  TestWindow window(Dialog({.open = open}, [] {
    return Scroll(Column({}, Probed(10, 300).element,
                         TextArea({.value = Signal<std::string>(Numbers(40)), .rows = 20})));
  }));
  window.root.OnFocusChange(true);
  window.Paint(300, 200);
  const Frame frame = window.Paint(300, 200);
  // The bottom of the area, which is far higher than the Scroll, is in view.
  // The last of that color, which the panel of the dialog has too.
  const Rect area = Filled(frame, kLightTheme.field).back();
  CHECK(area.y < 0);
  CHECK(area.y + area.height > 0);
  CHECK(area.y + area.height <= 200);
  // The text of the area stays at its start, with the caret below what is shown.
  CHECK(window.host.text_input->GetCaretRect().y == doctest::Approx(area.y + area.height - 1));
}

TEST_CASE("A double click right of a wrapped line selects there, not on the next line") {
  AreaWindow area({.value = Signal<std::string>("mmmmmmmmm nnnnnnnnn")});
  const size_t wrap = std::string("mmmmmmmmm ").size();
  area.Click(199, Row(0), 2);
  CHECK(area.selection() == TextSelection{.cursor = wrap, .anchor = wrap - 1});
  // It wraps there, so the caret after the space is on the next line.
  CHECK(area.caret().y == doctest::Approx(kTop + LineHeight()));
}

// A click of the pointer, of the secondary button too, at a place of a window.
void Click(TestWindow& window, float x, float y, int clicks,
           PointerButton button = PointerButton::kPrimary) {
  window.root.OnPointer({.action = PointerAction::kPress,
                         .position = {.x = x, .y = y},
                         .button = button,
                         .clicks = clicks});
  window.root.OnPointer(
    {.action = PointerAction::kRelease, .position = {.x = x, .y = y}, .button = button});
}

TEST_CASE("A drag after a triple click selects by paragraphs, after a double one by words") {
  const Signal<std::string> value("one two\nthree four\nfive six\nseven");
  AreaWindow area({.value = value});
  const auto y = [](int line) {
    return style::kFieldPaddingY + (LineHeight() * (static_cast<float>(line) + 0.5F));
  };
  const auto press = [&](int clicks) {
    area.window.root.OnPointer({.action = PointerAction::kPress,
                                .position = {.x = style::kFieldPaddingX + 3, .y = y(1)},
                                .button = PointerButton::kPrimary,
                                .clicks = clicks});
  };
  const auto selected = [&] {
    const auto [cursor, anchor] = area.selection();
    return value.Peek().substr(std::min(cursor, anchor),
                               std::max(cursor, anchor) - std::min(cursor, anchor));
  };
  press(3);
  CHECK(selected() == "three four");
  Send(area.window, PointerAction::kMove, style::kFieldPaddingX, y(2));
  CHECK(selected() == "three four\nfive six");
  Send(area.window, PointerAction::kMove, style::kFieldPaddingX + 100, y(0));
  CHECK(selected() == "one two\nthree four");
  CHECK(area.cursor() == 0);
  Send(area.window, PointerAction::kMove, style::kFieldPaddingX + 100, y(1));
  CHECK(selected() == "three four");
  Release(area.window, style::kFieldPaddingX, y(1));
  press(2);
  CHECK(selected() == "three");
  Send(area.window, PointerAction::kMove, style::kFieldPaddingX + 10, y(2));
  CHECK(selected() == "three four\nfive");
}

TEST_CASE("Lines selected by keys are the primary selection, and the middle button pastes it") {
  const Signal<std::string> value("one\ntwo\nthree");
  AreaWindow area({.value = value});
  area.Click(style::kFieldPaddingX, style::kFieldPaddingY + 2);
  area.Key(Key::kDown, {.shift = true});
  CHECK(area.window.host.primary == "one\n");
  area.Key(Key::kEnd, {.shift = true});
  CHECK(area.window.host.primary == "one\ntwo");
  Send(area.window, PointerAction::kPress, 190, style::kFieldPaddingY + 2, PointerButton::kMiddle);
  CHECK(area.cursor() == 3);
  CHECK(area.window.host.primary_requests == 1);
  area.window.root.OnPaste("\n1");
  CHECK(value.Peek() == "one\n1\ntwo\nthree");
}

TEST_CASE("Neither a click, a menu nor Select all scrolls what is around an area") {
  std::string paragraph;
  for (int i = 0; i < 120; ++i) {
    paragraph += "word ";
  }
  TestWindow window(
    Scroll(Column({}, TextArea({.value = Signal<std::string>(paragraph + "\nb"), .rows = 30}))));
  window.root.OnFocusChange(true);
  window.Paint();
  const auto top = [&window] { return Filled(window.Paint(), kLightTheme.field).at(0).y; };
  // The line at the bottom edge of the window, half in view.
  const float y = 98;
  SUBCASE("a click") { Click(window, 50, y, 1); }
  SUBCASE("a double click") { Click(window, 50, y, 2); }
  SUBCASE("a triple click") { Click(window, 50, y, 3); }
  SUBCASE("a right click") { Click(window, 50, y, 1, PointerButton::kSecondary); }
  SUBCASE("Select all") {
    Click(window, 50, 30, 1);
    Down(window, Key::kHome, {.control = true});
    window.Paint();
    Down(window, Key::kA, {.control = true});
  }
  CHECK(top() == 0);
}

TEST_CASE("A drag scrolls what is around an area to the caret") {
  TestWindow window(
    Scroll(Column({}, TextArea({.value = Signal<std::string>(Numbers(30)), .rows = 30}))));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, kLeft, 20);
  Send(window, PointerAction::kMove, kLeft, 140);
  CHECK(Filled(window.Paint(), kLightTheme.field).at(0).y < 0);
}

TEST_CASE("A click in a field that is partly in view does not scroll what is around it") {
  TestWindow window(
    Scroll(Column({}, Probed(10, 90).element, TextField({.value = Signal<std::string>("abc")}),
                  Probed(10, 90).element)));
  window.root.OnFocusChange(true);
  window.Paint();
  Click(window, kLeft, 96, 1);
  CHECK(window.host.text_input->selection().cursor == 0);
  CHECK(Filled(window.Paint(), kLightTheme.field).at(0).y == 90);
}

TEST_CASE("A right click and Select all leave the view of an area where it is") {
  AreaWindow area({.value = Signal<std::string>(Numbers(40)), .rows = 4});
  area.Focus();
  area.Ctrl(Key::kHome);
  area.Paint();
  area.Wheel(LineHeight() / 2);
  const float first = Runs(area.Paint()).at(0).origin.y;
  SUBCASE("a right click on the line that is half in view") {
    Click(area.window, 30, kTop + 2, 1, PointerButton::kSecondary);
    CHECK(area.window.host.popups.size() == 1);
  }
  SUBCASE("Select all") {
    area.Ctrl(Key::kA);
    CHECK(area.cursor() == area.client().text().size());
  }
  CHECK(Runs(area.Paint()).at(0).origin.y == first);
}

TEST_CASE("Two clicks on either half of the last letter of a word select the word") {
  AreaWindow area({.value = Signal<std::string>("Hello a world")});
  const auto pick = [&area](float x) {
    area.window.host.primary.clear();
    area.Click(kLeft + x, Row(0), 2);
    return area.window.host.primary;
  };
  CHECK(pick(Width("Hell") + 1) == "Hello");
  CHECK(pick(Width("Hello") - 1) == "Hello");
  CHECK(pick(Width("Hello a") - Width("a") + 1) == "a");
  CHECK(pick(Width("Hello a") - 1) == "a");
}

TEST_CASE("the app moves the caret of an area, which scrolls there") {
  const Signal<std::string> value{std::string("1\n2\n3\n4\n5\n6\n7\n8\n9")};
  const Signal<TextSelection> selection{TextSelection{}};
  TestWindow window(TextArea({.value = value, .selection = selection}));
  window.root.OnFocusChange(true);
  window.Paint(200, 60);
  Down(window, Key::kTab);
  window.Paint(200, 60);
  Down(window, Key::kDown);
  CHECK(selection.Peek() == TextSelection{.cursor = 2, .anchor = 2});
  selection.set({.cursor = 17, .anchor = 17});
  const std::vector<Rect> carets = Carets(window.Paint(200, 60));
  REQUIRE(carets.size() == 1);
  CHECK(carets[0].y > 0);
  CHECK(carets[0].y + carets[0].height <= 60);
}

TEST_CASE("the caret comes into view when the app sets it together with the text") {
  const Signal<std::string> value{std::string()};
  const Signal<TextSelection> selection{TextSelection{}};
  Element content = Text("");
  SUBCASE("in an area that scrolls") {
    content = Column({}, TextArea({.value = value, .selection = selection, .rows = 3}));
  }
  SUBCASE("in a Scroll around the area") {
    content = Scroll(TextArea({.value = value, .selection = selection, .rows = 60}));
  }
  TestWindow window(std::move(content));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  window.Paint();
  std::string lines;
  for (int i = 0; i < 50; ++i) {
    lines += "line\n";
  }
  {
    const Batch batch;
    value.set(lines);
    selection.set({.cursor = lines.size(), .anchor = lines.size()});
  }
  window.Paint();
  REQUIRE(window.host.text_input != nullptr);
  const Rect caret = window.host.text_input->GetCaretRect();
  CHECK(caret.y > 20);
  CHECK(caret.y + caret.height <= 100);
}

}  // namespace
}  // namespace mimikit
