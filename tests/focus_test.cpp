#include <array>
#include <cmath>
#include <cstddef>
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
#include "ui/widget.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// Two controls below each other: "a" from y 0 to 20, "b" from 20 to 40.
struct Pair {
  Pair() {
    auto first = std::make_unique<Control>(&log, "a");
    auto second = std::make_unique<Control>(&log, "b");
    a = first.get();
    b = second.get();
    window.emplace(Column({}, Element(std::move(first)), Element(std::move(second))));
    window->root.OnFocusChange(true);
    window->Paint();
  }

  // Returns what was logged since the last call.
  Log Take() { return std::exchange(log, {}); }

  Log log;
  Control* a = nullptr;
  Control* b = nullptr;
  std::optional<TestWindow> window;
};

void Move(TestWindow& window, float x, float y) { Send(window, PointerAction::kMove, x, y); }
void Leave(TestWindow& window) { window.root.OnPointer({.action = PointerAction::kLeave}); }

void Up(TestWindow& window, Key key, KeyModifiers modifiers = {}) {
  window.root.OnKey({.key = key, .modifiers = modifiers, .pressed = false});
}
void Tab(TestWindow& window) { Down(window, Key::kTab); }
void ShiftTab(TestWindow& window) { Down(window, Key::kTab, {.shift = true}); }

TEST_CASE("the hovered widget is the deepest one, and later children are on top") {
  Log log;
  auto outer = std::make_unique<Control>(&log, "outer");
  outer->Append(std::make_unique<Control>(&log, "first"));
  outer->Append(std::make_unique<Control>(&log, "second"));
  TestWindow window(Column({}, Element(std::move(outer))));
  window.Paint();
  Move(window, 5, 5);
  CHECK(log == Log{"second over", "second move"});
  log.clear();
  Leave(window);
  CHECK(log == Log{"second out"});
}

// Counts how often hit testing comes to it.
class Asked : public Control {
 public:
  using Control::Control;

  Widget* HitTest(Point point) override {
    ++asked;
    return Control::HitTest(point);
  }

  int asked = 0;
};

TEST_CASE("hit testing only goes where the point is") {
  Log log;
  auto first = std::make_unique<Asked>(&log, "first");
  auto second = std::make_unique<Asked>(&log, "second");
  const Asked* above = first.get();
  const Asked* below = second.get();
  TestWindow window(Column({}, Element(std::move(first)), Element(std::move(second))));
  window.Paint();
  Move(window, 5, 5);
  CHECK(above->asked > 0);
  CHECK(below->asked == 0);
}

TEST_CASE("a press captures the pointer until the release") {
  Pair pair;
  TestWindow& window = *pair.window;
  Press(window, 5, 5);
  CHECK(pair.Take() == Log{"a over", "a focus", "a press"});
  Move(window, 5, 25);
  CHECK(pair.Take() == Log{"a out", "a move"});
  Move(window, 5, 5);
  CHECK(pair.Take() == Log{"a over", "a move"});
  Release(window, 5, 25);
  CHECK(pair.Take() == Log{"a out", "a release", "b over"});
}

TEST_CASE("leaving the window or losing its focus ends a press") {
  Pair pair;
  TestWindow& window = *pair.window;
  Press(window, 5, 5);
  pair.Take();
  Leave(window);
  CHECK(pair.Take() == Log{"a leave", "a out"});
  Press(window, 5, 5);
  pair.Take();
  window.root.OnFocusChange(false);
  CHECK(pair.Take() == Log{"a leave", "a blur"});
  Move(window, 5, 25);
  CHECK(pair.Take() == Log{"a out", "b over", "b move"});
}

TEST_CASE("another button neither captures nor is lost during a press") {
  Pair pair;
  TestWindow& window = *pair.window;
  Send(window, PointerAction::kPress, 5, 5, PointerButton::kSecondary);
  pair.Take();
  Move(window, 5, 25);
  CHECK(pair.Take() == Log{"a out", "b over", "b move"});
  Press(window, 5, 25);
  pair.Take();
  Send(window, PointerAction::kPress, 5, 5, PointerButton::kSecondary);
  CHECK(pair.Take() == Log{"b out", "b press"});
}

TEST_CASE("the host is told the shape of the hovered widget when it changes") {
  using enum CursorShape;
  Pair pair;
  pair.b->shape = kText;
  TestWindow& window = *pair.window;
  const std::vector<CursorShape>& cursors = window.host.cursors;
  Move(window, 5, 5);
  CHECK(cursors.empty());
  Move(window, 5, 25);
  Move(window, 6, 25);
  CHECK(cursors == std::vector{kText});
  Leave(window);
  CHECK(cursors == std::vector{kText, kDefault});
  // The next entry is told anew.
  Move(window, 5, 25);
  CHECK(cursors == std::vector{kText, kDefault, kText});
  // Without an event, a change under a still pointer is found by the next Paint.
  pair.b->shape = kDefault;
  window.Paint();
  CHECK(cursors == std::vector{kText, kDefault, kText, kDefault});
}

TEST_CASE("a press keeps the shape of its widget until it ends") {
  using enum CursorShape;
  Pair pair;
  pair.a->shape = kText;
  TestWindow& window = *pair.window;
  const std::vector<CursorShape>& cursors = window.host.cursors;
  Press(window, 5, 5);
  Move(window, 5, 25);
  Move(window, 500, 500);
  window.Paint();
  CHECK(cursors == std::vector{kText});
  Release(window, 5, 25);
  CHECK(cursors == std::vector{kText, kDefault});

  // Nor does a press elsewhere take the shape of what it comes over.
  Press(window, 5, 25);
  Move(window, 5, 5);
  CHECK(cursors == std::vector{kText, kDefault});
  Release(window, 5, 5);
  CHECK(cursors == std::vector{kText, kDefault, kText});
}

TEST_CASE("a press focuses what it is on, or nothing") {
  Pair pair;
  TestWindow& window = *pair.window;
  Press(window, 5, 5);
  Release(window, 5, 5);
  pair.Take();
  Press(window, 5, 25);
  CHECK(pair.Take() == Log{"a out", "b over", "a blur", "b focus", "b press"});
  Release(window, 5, 25);
  Press(window, 5, 80);
  pair.Take();
  Down(window, Key::kEnter);
  CHECK(pair.Take().empty());
}

TEST_CASE("a focus that is cleared does not come back by itself") {
  const Signal<bool> disabled(false);
  int clicks = 0;
  TestWindow window(
    Column({}, Button({.label = "a", .on_click = [&clicks] { ++clicks; }}),
           Button({.label = "b", .on_click = [&clicks] { clicks += 10; }, .disabled = disabled})));
  window.root.OnFocusChange(true);
  window.Paint();
  ShiftTab(window);
  disabled.set(true);  // It would get the focus back.
  window.Paint();
  window.root.ClearFocus();
  disabled.set(false);
  window.Paint();
  Down(window, Key::kEnter);
  CHECK(clicks == 0);
  Tab(window);
  Down(window, Key::kEnter);
  CHECK(clicks == 1);
}

TEST_CASE("a focus that is cleared in a dialog comes back behind it") {
  int clicks = 0;
  const Signal<bool> open{false};
  TestWindow window(Column({}, Button({.label = "a", .on_click = [&clicks] { ++clicks; }}),
                           Dialog({.open = open}, [&clicks] {
                             return Button({.label = "b", .on_click = [&clicks] { clicks += 10; }});
                           })));
  window.root.OnFocusChange(true);
  window.Paint();
  Tab(window);
  open.set(true);
  window.Paint();
  window.root.ClearFocus();
  window.Paint();
  Down(window, Key::kEnter);
  CHECK(clicks == 0);
  open.set(false);
  window.Paint();
  Down(window, Key::kEnter);
  CHECK(clicks == 1);
}

TEST_CASE("clearing the focus ends a composition and keeps its text") {
  const Signal<std::string> value{""};
  TestWindow window(TextField({.value = value}));
  window.root.OnFocusChange(true);
  window.Paint();
  Tab(window);
  window.root.OnTextInput({.preedit = "việt", .preedit_cursor = TextRange{6, 6}});
  window.root.ClearFocus();
  CHECK(value.Peek() == "việt");
  CHECK(window.host.text_input == nullptr);
}

TEST_CASE("a focus that was asked for before is cleared as well") {
  const FocusHandle focus;
  focus.Focus();
  TestWindow window(TextField({.value = Signal<std::string>{""}, .focus = focus}));
  window.root.OnFocusChange(true);
  window.root.ClearFocus();
  window.Paint();
  CHECK(window.host.text_input == nullptr);
}

TEST_CASE("a press below a focusable widget focuses that one") {
  Log log;
  auto outer = std::make_unique<Control>(&log, "outer");
  auto inner = std::make_unique<Control>(&log, "inner");
  inner->can_focus = false;
  inner->handles_keys = false;
  outer->Append(std::move(inner));
  TestWindow window(Column({}, Element(std::move(outer))));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 5, 5);
  CHECK(log == Log{"inner over", "outer focus", "inner press"});
}

TEST_CASE("keys go to the focused widget and up until one handles them") {
  Log log;
  auto outer = std::make_unique<Control>(&log, "outer");
  auto inner = std::make_unique<Control>(&log, "inner");
  outer->can_focus = false;
  Control* child = inner.get();
  outer->Append(std::move(inner));
  TestWindow window(Column({}, Element(std::move(outer))));
  window.Paint();
  Down(window, Key::kDown);
  CHECK(log.empty());
  Tab(window);
  log.clear();
  Down(window, Key::kDown);
  CHECK(log == Log{"inner key"});
  log.clear();
  child->handles_keys = false;
  Up(window, Key::kDown);
  CHECK(log == Log{"inner key", "outer key"});
}

TEST_CASE("Tab moves the focus in tree order and wraps") {
  Pair pair;
  TestWindow& window = *pair.window;
  Tab(window);
  CHECK(pair.Take() == Log{"a ring"});
  Up(window, Key::kTab);
  CHECK(pair.Take().empty());
  Tab(window);
  CHECK(pair.Take() == Log{"a blur", "b ring"});
  Tab(window);
  CHECK(pair.Take() == Log{"b blur", "a ring"});
  ShiftTab(window);
  CHECK(pair.Take() == Log{"a blur", "b ring"});
}

TEST_CASE("Shift+Tab without a focus starts at the end") {
  Pair pair;
  ShiftTab(*pair.window);
  CHECK(pair.Take() == Log{"b ring"});
}

TEST_CASE("Tab with control, alt or super is a key like any other") {
  Pair pair;
  TestWindow& window = *pair.window;
  for (const KeyModifiers modifiers :
       {KeyModifiers{.control = true}, KeyModifiers{.alt = true}, KeyModifiers{.super = true}}) {
    Down(window, Key::kTab, modifiers);
    CHECK(pair.Take().empty());
  }
  Tab(window);
  pair.Take();
  Down(window, Key::kTab, {.control = true});
  CHECK(pair.Take() == Log{"a key"});
}

TEST_CASE("Tab skips what cannot be focused") {
  Pair pair;
  TestWindow& window = *pair.window;
  pair.a->can_focus = false;
  Tab(window);
  Tab(window);
  CHECK(pair.Take() == Log{"b ring", "b ring"});
  pair.b->can_focus = false;
  pair.b->DropInput();
  CHECK(pair.Take() == Log{"b blur"});
  Tab(window);
  CHECK(pair.Take().empty());
}

// Four focusable widgets in one that is not, so that any of them can be taken out.
struct Four {
  Four() {
    auto holder = std::make_unique<Control>(&log, "holder");
    parent = holder.get();
    parent->can_focus = false;
    for (const char* name : {"a", "b", "c", "d"}) {
      auto child = std::make_unique<Control>(&log, name);
      items.push_back(child.get());
      parent->Append(std::move(child));
    }
    window.emplace(Column({}, Element(std::move(holder))));
    window->root.OnFocusChange(true);
    window->Paint();
  }

  // Returns the name of the widget that a Tab or Shift+Tab focuses.
  std::string Next(bool backwards = false) {
    log.clear();
    backwards ? ShiftTab(*window) : Tab(*window);
    for (const std::string& line : log) {
      if (line.ends_with(" ring")) {
        return line.substr(0, line.size() - 5);
      }
    }
    return {};
  }

  // The focused widget stops being focusable, as a button that is disabled does.
  void Disable(std::size_t index) {
    items[index]->can_focus = false;
    items[index]->DropInput();
  }

  Log log;
  Control* parent = nullptr;
  std::vector<Control*> items;
  std::optional<TestWindow> window;
};

TEST_CASE("Tab goes on from where a widget lost the focus") {
  Four four;
  four.Next();
  CHECK(four.Next() == "b");
  SUBCASE("disabled") {
    four.Disable(1);
    CHECK(four.Next() == "c");
  }
  SUBCASE("disabled, backwards") {
    four.Disable(1);
    CHECK(four.Next(true) == "a");
  }
  SUBCASE("removed") {
    four.parent->Remove(*four.items[1]);
    CHECK(four.Next() == "c");
  }
  SUBCASE("removed, backwards") {
    four.parent->Remove(*four.items[1]);
    CHECK(four.Next(true) == "a");
  }
  SUBCASE("removed, and then its neighbours") {
    four.parent->Remove(*four.items[1]);
    four.parent->Remove(*four.items[0]);
    four.parent->Remove(*four.items[2]);
    CHECK(four.Next() == "d");
  }
  SUBCASE("focusable again before the Tab") {
    four.Disable(1);
    four.items[1]->can_focus = true;
    CHECK(four.Next() == "c");
  }
  SUBCASE("found not to be focusable by the Tab itself") {
    four.items[1]->can_focus = false;
    CHECK(four.Next() == "c");
  }
  SUBCASE("found not to be focusable by the next frame") {
    four.items[1]->can_focus = false;
    four.log.clear();
    four.items[1]->RequestPaint();
    four.window->Paint();
    CHECK(four.log == Log{"b blur"});
    CHECK(four.Next() == "c");
  }
  SUBCASE("until a press") {
    four.Disable(1);
    Press(*four.window, 5, 90);
    Release(*four.window, 5, 90);
    CHECK(four.Next() == "a");
  }
}

TEST_CASE("Tab wraps from where the last widget lost the focus") {
  Four four;
  four.Next(true);
  SUBCASE("to the first") {
    four.Disable(3);
    CHECK(four.Next() == "a");
  }
  SUBCASE("or back to the one before") {
    four.parent->Remove(*four.items[3]);
    CHECK(four.Next(true) == "c");
  }
  SUBCASE("or to itself, if it is the only one") {
    for (std::size_t i = 0; i < 3; ++i) {
      four.items[i]->can_focus = false;
    }
    four.Disable(3);
    four.items[3]->can_focus = true;
    CHECK(four.Next() == "d");
    four.Disable(3);
    four.items[3]->can_focus = true;
    CHECK(four.Next(true) == "d");
  }
}

TEST_CASE("the ring is shown after the keyboard only, and not while the window has no focus") {
  Pair pair;
  TestWindow& window = *pair.window;
  Tab(window);
  pair.Take();
  window.root.OnFocusChange(false);
  CHECK(pair.Take() == Log{"a blur"});
  window.root.OnFocusChange(true);
  CHECK(pair.Take() == Log{"a ring"});
  Press(window, 5, 5);
  CHECK(pair.Take() == Log{"a over", "a focus", "a press"});
}

TEST_CASE("the widget under a still pointer is found again after a layout") {
  Log log;
  const Signal<std::string> above("a");
  auto control = std::make_unique<Control>(&log, "a");
  TestWindow window(Column({}, Text(above), Element(std::move(control))));
  window.Paint();
  const float height = TextSize("a").height;
  Move(window, 5, height + 5);
  log.clear();
  above.set("a\nb\nc\nd");
  window.Paint();
  CHECK(log == Log{"a out"});
  log.clear();
  above.set("a");
  window.Paint();
  CHECK(log == Log{"a over"});
}

TEST_CASE("a removed widget is forgotten") {
  Log log;
  auto holder = std::make_unique<Control>(&log, "holder");
  Control* parent = holder.get();
  auto child = std::make_unique<Control>(&log, "child");
  auto grandchild = std::make_unique<Control>(&log, "grandchild");
  child->Append(std::move(grandchild));
  Control* removed = child.get();
  parent->Append(std::move(child));
  TestWindow window(Column({}, Element(std::move(holder))));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 5, 5);
  log.clear();
  std::unique_ptr<Widget> taken = parent->Remove(*removed);
  CHECK(log == Log{"grandchild leave", "grandchild blur", "grandchild out"});
  CHECK(taken->parent() == nullptr);
  CHECK(window.host.invalidations == 1);
  taken.reset();
  log.clear();
  Down(window, Key::kEnter);
  CHECK(log.empty());
  window.Paint();
  CHECK(log == Log{"holder over"});
  log.clear();
  Release(window, 5, 5);
  CHECK(log == Log{"holder release"});
}

// A column of buttons "a", "b" and "c", each counting its clicks.
struct Buttons {
  Buttons() : window(Column({}, Make("a", 0), Make("b", 1), Make("c", 2))) {
    window.root.OnFocusChange(true);
    Paint();
    height = TextSize("a").height + (2 * style::kButtonPaddingY);
  }

  Element Make(const std::string& label, size_t index) {
    return Button({.label = label,
                   .on_click = [this, index] { ++clicks[index]; },
                   .disabled = disabled[index]});
  }

  void Paint() { frame = window.Paint(200, 200); }
  // The rectangle of a button, as last painted.
  RoundedRect Rect(size_t index) {
    Paint();
    size_t seen = 0;
    for (const FrameItem& item : frame.items) {
      if (const auto* rect = std::get_if<RoundedRect>(&item); rect != nullptr && seen++ == index) {
        return *rect;
      }
    }
    FAIL("no such button");
    return {};
  }
  Color Fill(size_t index) { return Rect(index).fill; }
  bool Ring(size_t index) { return Rect(index).border_width > 0; }
  float Middle(size_t index) const { return (static_cast<float>(index) + 0.5F) * height; }

  std::array<Signal<bool>, 3> disabled{Signal(false), Signal(false), Signal(false)};
  std::array<int, 3> clicks{};
  TestWindow window;
  Frame frame;
  float height = 0;
};

using Clicks = std::array<int, 3>;

TEST_CASE("a button is as large as its label and padding, and centers it when stretched") {
  const Size label = TextSize("Ok");
  const auto place = [](Align align) {
    TestWindow window(Column({.align = align}, Button({.label = "Ok"})));
    const Frame frame = window.Paint();
    return std::pair(std::get<RoundedRect>(frame.items.at(0)).rect, Runs(frame).at(0).origin.x);
  };
  const auto [small, small_x] = place(Align::kStart);
  CHECK(small.width == std::round(label.width + (2 * style::kButtonPaddingX)));
  CHECK(small.height == std::round(label.height + (2 * style::kButtonPaddingY)));
  CHECK(small_x == doctest::Approx(style::kButtonPaddingX));
  const auto [wide, wide_x] = place(Align::kStretch);
  CHECK(wide.width == 200);
  CHECK(wide_x == doctest::Approx((200 - label.width) / 2));
}

TEST_CASE("a button has its role and follows its label") {
  const Signal<std::string> label("a");
  const std::unique_ptr<Widget> widget = Button({.label = label}).Take();
  CHECK(widget->role() == Role::kButton);
  TestWindow window(Column({.align = Align::kStart}, Button({.label = label})));
  const Frame before = window.Paint();
  label.set("aaaa");
  CHECK(window.host.invalidations == 1);
  const Frame after = window.Paint();
  CHECK(std::get<RoundedRect>(after.items.at(0)).rect.width >
        std::get<RoundedRect>(before.items.at(0)).rect.width);
}

TEST_CASE("a press and release on a button clicks it") {
  Buttons buttons;
  TestWindow& window = buttons.window;
  Move(window, 5, buttons.Middle(0));
  CHECK(buttons.Fill(0) == kLightTheme.button_hovered);
  Press(window, 5, buttons.Middle(0));
  CHECK(buttons.Fill(0) == kLightTheme.button_pressed);
  CHECK(buttons.clicks == Clicks{});
  Release(window, 5, buttons.Middle(0));
  CHECK(buttons.clicks == Clicks{1, 0, 0});
  CHECK(buttons.Fill(0) == kLightTheme.button_hovered);
  CHECK(!buttons.Ring(0));
  Leave(window);
  CHECK(buttons.Fill(0) == kLightTheme.button);
}

TEST_CASE("a release outside does not click") {
  Buttons buttons;
  TestWindow& window = buttons.window;
  Press(window, 5, buttons.Middle(0));
  Move(window, 5, buttons.Middle(1));
  CHECK(buttons.Fill(0) == kLightTheme.button);
  CHECK(buttons.Fill(1) == kLightTheme.button);
  Release(window, 5, buttons.Middle(1));
  CHECK(buttons.clicks == Clicks{});
  CHECK(buttons.Fill(1) == kLightTheme.button_hovered);
}

TEST_CASE("a press that leaves the button and returns clicks") {
  Buttons buttons;
  TestWindow& window = buttons.window;
  Press(window, 5, buttons.Middle(0));
  Move(window, 5, 190);
  Move(window, 5, buttons.Middle(0));
  CHECK(buttons.Fill(0) == kLightTheme.button_pressed);
  Release(window, 5, buttons.Middle(0));
  CHECK(buttons.clicks == Clicks{1, 0, 0});
}

TEST_CASE("other pointer buttons do not click") {
  Buttons buttons;
  TestWindow& window = buttons.window;
  Send(window, PointerAction::kPress, 5, buttons.Middle(0), PointerButton::kSecondary);
  Send(window, PointerAction::kRelease, 5, buttons.Middle(0), PointerButton::kSecondary);
  CHECK(buttons.clicks == Clicks{});
}

TEST_CASE("a press given up does not click") {
  Buttons buttons;
  TestWindow& window = buttons.window;
  Press(window, 5, buttons.Middle(0));
  SUBCASE("by leaving the window") { Leave(window); }
  SUBCASE("by the window losing the focus") {
    window.root.OnFocusChange(false);
    window.root.OnFocusChange(true);
  }
  SUBCASE("by disabling the button") {
    buttons.disabled[0].set(true);
    CHECK(buttons.Fill(0) == kLightTheme.button_disabled);
    buttons.disabled[0].set(false);
  }
  Release(window, 5, buttons.Middle(0));
  CHECK(buttons.clicks == Clicks{});
}

TEST_CASE("Enter clicks on the press and Space on the release") {
  Buttons buttons;
  TestWindow& window = buttons.window;
  Tab(window);
  Down(window, Key::kEnter);
  CHECK(buttons.clicks == Clicks{1, 0, 0});
  Up(window, Key::kEnter);
  Down(window, Key::kSpace);
  CHECK(buttons.clicks == Clicks{1, 0, 0});
  CHECK(buttons.Fill(0) == kLightTheme.button_pressed);
  // A modifier that joined does not keep the button down.
  Up(window, Key::kSpace, {.control = true});
  CHECK(buttons.clicks == Clicks{2, 0, 0});
  CHECK(buttons.Fill(0) == kLightTheme.button);
  Down(window, Key::kEnter, {.control = true});
  Down(window, Key::kSpace, {.alt = true});
  Up(window, Key::kSpace);
  CHECK(buttons.clicks == Clicks{2, 0, 0});
}

TEST_CASE("Space that lost the focus does not click") {
  Buttons buttons;
  TestWindow& window = buttons.window;
  Tab(window);
  Down(window, Key::kSpace);
  SUBCASE("to another widget") {
    Tab(window);
    ShiftTab(window);
  }
  SUBCASE("with the window") {
    window.root.OnFocusChange(false);
    window.root.OnFocusChange(true);
  }
  Up(window, Key::kSpace);
  CHECK(buttons.clicks == Clicks{});
  CHECK(buttons.Fill(0) == kLightTheme.button);
}

TEST_CASE("a held Enter or Space clicks once") {
  Buttons buttons;
  TestWindow& window = buttons.window;
  const auto repeat = [&window](Key key) { window.root.OnKey({.key = key, .repeated = true}); };
  Tab(window);
  Down(window, Key::kEnter);
  repeat(Key::kEnter);
  CHECK(buttons.clicks == Clicks{1, 0, 0});
  Down(window, Key::kSpace);
  repeat(Key::kSpace);
  Up(window, Key::kSpace);
  CHECK(buttons.clicks == Clicks{2, 0, 0});
  // Space that was held while the focus moved does not arm the next button.
  Down(window, Key::kSpace);
  Tab(window);
  repeat(Key::kSpace);
  Up(window, Key::kSpace);
  CHECK(buttons.clicks == Clicks{2, 0, 0});
  // The repeats are still the button's, so nothing above it acts on them.
  const std::unique_ptr<Widget> button = Button({.label = "a"}).Take();
  CHECK(button->OnKey({.key = Key::kEnter, .repeated = true}));
  CHECK(button->OnKey({.key = Key::kSpace, .repeated = true}));
}

TEST_CASE("the ring of a button follows the keyboard") {
  Buttons buttons;
  TestWindow& window = buttons.window;
  Tab(window);
  CHECK(buttons.Ring(0));
  CHECK(buttons.Rect(0).border_color == kLightTheme.ring);
  window.root.OnFocusChange(false);
  CHECK(!buttons.Ring(0));
  window.root.OnFocusChange(true);
  CHECK(buttons.Ring(0));
  Press(window, 5, buttons.Middle(0));
  CHECK(!buttons.Ring(0));
}

TEST_CASE("disabled buttons are skipped, lose the focus and ignore input") {
  Buttons buttons;
  TestWindow& window = buttons.window;
  buttons.disabled[1].set(true);
  Tab(window);
  Tab(window);
  CHECK(buttons.Ring(2));
  buttons.disabled[2].set(true);
  CHECK(!buttons.Ring(2));
  Down(window, Key::kEnter);
  Move(window, 5, buttons.Middle(2));
  Press(window, 5, buttons.Middle(2));
  Release(window, 5, buttons.Middle(2));
  CHECK(buttons.Fill(2) == kLightTheme.button_disabled);
  CHECK(buttons.clicks == Clicks{});
  buttons.disabled[0].set(true);
  Tab(window);
  Down(window, Key::kEnter);
  CHECK(buttons.clicks == Clicks{});
  buttons.Paint();
  CHECK(Runs(buttons.frame).at(0).color == kLightTheme.disabled_text);
}

TEST_CASE("a button that is enabled again gets the focus back") {
  Buttons buttons;
  TestWindow& window = buttons.window;
  Tab(window);
  Tab(window);
  buttons.disabled[1].set(true);
  buttons.Paint();
  SUBCASE("with the next frame") {
    buttons.disabled[1].set(false);
    CHECK(buttons.Ring(1));
  }
  SUBCASE("before a key that comes earlier") {
    buttons.disabled[1].set(false);
    Down(window, Key::kEnter);
    CHECK(buttons.clicks == Clicks{0, 1, 0});
  }
  SUBCASE("but not once Tab has moved on") {
    Tab(window);
    buttons.disabled[1].set(false);
    CHECK(!buttons.Ring(1));
    CHECK(buttons.Ring(2));
  }
  SUBCASE("but not after a press elsewhere") {
    Press(window, 5, 190);
    Release(window, 5, 190);
    buttons.disabled[1].set(false);
    buttons.Paint();
    Down(window, Key::kEnter);
    CHECK(buttons.clicks == Clicks{});
  }
}

TEST_CASE("a button that was clicked with the pointer gets the focus back without the ring") {
  Buttons buttons;
  TestWindow& window = buttons.window;
  Press(window, 5, buttons.Middle(1));
  Release(window, 5, buttons.Middle(1));
  buttons.disabled[1].set(true);
  buttons.Paint();
  buttons.disabled[1].set(false);
  CHECK(!buttons.Ring(1));
  Down(window, Key::kEnter);
  CHECK(buttons.clicks == Clicks{0, 2, 0});
}

TEST_CASE("a double click on a button that the first click disables leaves it the focus to come") {
  Buttons buttons;
  TestWindow& window = buttons.window;
  Press(window, 5, buttons.Middle(1));
  Release(window, 5, buttons.Middle(1));
  buttons.disabled[1].set(true);
  buttons.Paint();
  Press(window, 5, buttons.Middle(1));
  Release(window, 5, buttons.Middle(1));
  buttons.disabled[1].set(false);
  buttons.Paint();
  Down(window, Key::kEnter);
  CHECK(buttons.clicks == Clicks{0, 2, 0});
}

TEST_CASE("a button that is enabled behind a dialog gets the focus back once that closes") {
  int clicks = 0;
  const Signal<bool> disabled{false};
  const Signal<bool> open{false};
  TestWindow window(
    Column({}, Button({.label = "a", .on_click = [&clicks] { ++clicks; }, .disabled = disabled}),
           Dialog({.open = open}, [] { return Button({.label = "b"}); })));
  window.root.OnFocusChange(true);
  window.Paint();
  Tab(window);
  disabled.set(true);
  open.set(true);
  window.Paint();
  SUBCASE("enabled before") {
    disabled.set(false);
    window.Paint();
    Down(window, Key::kEnter);
    CHECK(clicks == 0);
    open.set(false);
  }
  SUBCASE("enabled after") {
    open.set(false);
    window.Paint();
    disabled.set(false);
  }
  window.Paint();
  Down(window, Key::kEnter);
  CHECK(clicks == 1);
}

TEST_CASE("a field that is enabled again gets the input method back") {
  const Signal<std::string> value{""};
  const Signal<bool> disabled{false};
  TestWindow window(TextField({.value = value, .disabled = disabled}));
  window.root.OnFocusChange(true);
  window.Paint();
  Tab(window);
  REQUIRE(window.host.text_input != nullptr);
  disabled.set(true);
  window.Paint();
  CHECK(window.host.text_input == nullptr);
  disabled.set(false);
  window.Paint();
  CHECK(window.host.text_input != nullptr);
}

TEST_CASE("a button that was always disabled is skipped") {
  int clicks = 0;
  TestWindow window(Column({}, Button({.label = "a", .disabled = true}),
                           Button({.label = "b", .on_click = [&clicks] { ++clicks; }})));
  window.root.OnFocusChange(true);
  window.Paint();
  Tab(window);
  Down(window, Key::kEnter);
  CHECK(clicks == 1);
  Move(window, 5, 5);
  const Frame frame = window.Paint();
  CHECK(std::get<RoundedRect>(frame.items.at(0)).fill == kLightTheme.button_disabled);
  CHECK(std::get<RoundedRect>(frame.items.at(0)).border_width == 0);
}

TEST_CASE("Tab goes through nested containers in tree order") {
  std::string clicked;
  const auto button = [&clicked](const std::string& name) {
    return Button({.label = name, .on_click = [&clicked, name] { clicked += name; }});
  };
  TestWindow window(
    Column({}, Row({}, button("a"), Column({}, button("b"), Text("-"))), Row({}, button("c"))));
  window.Paint();
  for (int i = 0; i < 4; ++i) {
    Tab(window);
    Down(window, Key::kEnter);
  }
  ShiftTab(window);
  Down(window, Key::kEnter);
  CHECK(clicked == "abcac");
}

TEST_CASE("no frame is asked for when nothing changes") {
  Buttons buttons;
  TestWindow& window = buttons.window;
  Move(window, 5, buttons.Middle(0));
  buttons.Paint();
  const int invalidations = window.host.invalidations;
  Move(window, 6, buttons.Middle(0));
  buttons.disabled[1].set(false);
  window.root.OnFocusChange(true);
  Down(window, Key::kEscape);
  Move(window, 7, buttons.Middle(0));
  buttons.Paint();
  buttons.Paint();
  CHECK(window.host.invalidations == invalidations);
}

// Holds buttons and takes one out when told, as If and For will.
class Holder : public Widget {
 public:
  Holder(const Signal<bool>& gone, Element child) : Widget(Role::kGroup) {
    Append(std::move(child).Take());
    effect_.emplace([this, gone] {
      if (gone.get() && !children().empty()) {
        Remove(*children()[0]);
      }
    });
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    return children().empty() ? Size{} : children()[0]->Measure(constraints, context);
  }
  void OnArrange(LayoutContext& context) override {
    if (!children().empty()) {
      children()[0]->Arrange(bounds(), context);
    }
  }

 private:
  std::optional<Effect> effect_;
};

TEST_CASE("a button that its own click removes is forgotten") {
  const Signal<bool> gone(false);
  int clicks = 0;
  auto holder = std::make_unique<Holder>(gone, Button({.label = "a", .on_click = [gone, &clicks] {
                                                         ++clicks;
                                                         gone.set(true);
                                                       }}));
  TestWindow window(Column({}, Element(std::move(holder))));
  window.root.OnFocusChange(true);
  window.Paint();
  SUBCASE("clicked with the pointer") {
    Press(window, 5, 5);
    Release(window, 5, 5);
  }
  SUBCASE("with Enter") {
    Tab(window);
    Down(window, Key::kEnter);
  }
  SUBCASE("with Space, while the pointer is on it") {
    Move(window, 5, 5);
    Tab(window);
    Down(window, Key::kSpace);
    Up(window, Key::kSpace);
  }
  CHECK(clicks == 1);
  CHECK(window.Paint().items.empty());
  Press(window, 5, 5);
  Release(window, 5, 5);
  Down(window, Key::kEnter);
  Tab(window);
  Leave(window);
  CHECK(clicks == 1);
}

// Takes the focus from a press, but Tab does not stop at it.
class PressOnly : public Control {
 public:
  using Control::Control;

  bool tab_stop() const override { return false; }
};

// "a", "p" for presses only and "b", below each other.
struct Trio {
  explicit Trio(bool tab_stops = true) {
    auto first = std::make_unique<Control>(&log, "a");
    auto second = std::make_unique<PressOnly>(&log, "p");
    auto third = std::make_unique<Control>(&log, "b");
    first->can_focus = tab_stops;
    third->can_focus = tab_stops;
    window.emplace(
      Column({}, Element(std::move(first)), Element(std::move(second)), Element(std::move(third))));
    window->root.OnFocusChange(true);
    window->Paint();
  }

  // Presses a key, and returns the name of the widget that got it.
  std::string Focused() {
    log.clear();
    Down(*window, Key::kDown);
    return log.empty() ? "" : log.front().substr(0, log.front().find(' '));
  }

  Log log;
  std::optional<TestWindow> window;
};

TEST_CASE("Tab passes over a widget that only a press gives the focus to") {
  Trio trio;
  TestWindow& window = *trio.window;
  Tab(window);
  CHECK(trio.Focused() == "a");
  Tab(window);
  CHECK(trio.Focused() == "b");
  ShiftTab(window);
  CHECK(trio.Focused() == "a");
}

TEST_CASE("Tab goes on from the place of a widget that a press gave the focus to") {
  Trio trio;
  TestWindow& window = *trio.window;
  Press(window, 5, 25);
  Release(window, 5, 25);
  CHECK(trio.Focused() == "p");
  Tab(window);
  CHECK(trio.Focused() == "b");
  Press(window, 5, 25);
  Release(window, 5, 25);
  ShiftTab(window);
  CHECK(trio.Focused() == "a");
}

TEST_CASE("a new dialog passes over what only a press gives the focus to") {
  Log log;
  Signal<bool> open{false};
  TestWindow window(Column({}, Dialog({.open = open}, [&log] {
                             return Column({}, Element(std::make_unique<PressOnly>(&log, "p")),
                                           Element(std::make_unique<Control>(&log, "x")));
                           })));
  window.root.OnFocusChange(true);
  window.Paint();
  open.set(true);
  window.Paint();
  log.clear();
  Down(window, Key::kDown);
  CHECK(log == Log{"x key"});
}

TEST_CASE("Tab leaves the focus where a press put it if there is no tab stop") {
  Trio trio(false);
  TestWindow& window = *trio.window;
  Press(window, 5, 25);
  Release(window, 5, 25);
  Tab(window);
  CHECK(trio.Focused() == "p");
}

}  // namespace
}  // namespace mimikit
