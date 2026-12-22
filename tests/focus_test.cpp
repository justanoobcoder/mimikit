#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/widget.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// A focusable widget of 40 by 20, or around others, that records what it is told.
class Control : public Widget {
 public:
  explicit Control(std::vector<std::string>* log, std::string name)
      : Widget(Role::kGroup), log_(log), name_(std::move(name)) {}

  bool focusable() const override { return can_focus; }
  void OnPointer(const PointerEvent& event) override {
    constexpr const char* kActions[] = {"move", "press", "release", "leave"};
    Log(kActions[static_cast<int>(event.action)]);
  }
  bool OnKey(const KeyEvent& /*event*/) override {
    Log("key");
    return handles_keys;
  }
  void OnHover(bool hovered) override { Log(hovered ? "over" : "out"); }
  void OnFocusChange(bool focused, bool ring) override {
    const char* shown = ring ? "ring" : "focus";
    Log(focused ? shown : "blur");
  }

  using Widget::Append;
  using Widget::DropInput;
  using Widget::Remove;

  bool can_focus = true;
  bool handles_keys = true;

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    Size size{.width = 40, .height = 20};
    for (const std::unique_ptr<Widget>& child : children()) {
      size = child->Measure(constraints, context);
    }
    return size;
  }

  void OnArrange(LayoutContext& context) override {
    for (const std::unique_ptr<Widget>& child : children()) {
      child->Arrange(bounds(), context);
    }
  }

 private:
  void Log(const char* what) { log_->push_back(name_ + " " + what); }

  std::vector<std::string>* log_;
  std::string name_;
};

using Log = std::vector<std::string>;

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

void Send(TestWindow& window, PointerAction action, float x, float y,
          PointerButton button = PointerButton::kNone) {
  window.root.OnPointer({.action = action, .position = {.x = x, .y = y}, .button = button});
}
void Move(TestWindow& window, float x, float y) { Send(window, PointerAction::kMove, x, y); }
void Press(TestWindow& window, float x, float y) {
  Send(window, PointerAction::kPress, x, y, PointerButton::kPrimary);
}
void Release(TestWindow& window, float x, float y) {
  Send(window, PointerAction::kRelease, x, y, PointerButton::kPrimary);
}
void Leave(TestWindow& window) { window.root.OnPointer({.action = PointerAction::kLeave}); }

void Down(TestWindow& window, Key key, KeyModifiers modifiers = {}) {
  window.root.OnKey({.key = key, .modifiers = modifiers});
}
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
  CHECK(window.invalidations == 1);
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

}  // namespace
}  // namespace mimikit
