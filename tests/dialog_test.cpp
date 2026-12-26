#include <algorithm>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

constexpr float kWidth = 400;
constexpr float kHeight = 300;
constexpr float kPadding = 16;  // The default.

void Tab(TestWindow& window) { Down(window, Key::kTab); }
void Escape(TestWindow& window) { Down(window, Key::kEscape); }

Frame Paint(TestWindow& window) { return window.Paint(kWidth, kHeight); }

// A widget that records, and can be looked at once it is built.
Element Recorder(Log& log, const std::string& name, Control** made = nullptr) {
  auto control = std::make_unique<Control>(&log, name);
  control->handles_keys = false;
  if (made != nullptr) {
    *made = control.get();
  }
  return Element(std::move(control));
}

bool Has(const Log& log, const std::string& entry) {
  return std::ranges::find(log, entry) != log.end();
}

// The number of scrims in a frame, which is that of the dialogs.
int Scrims(const Frame& frame) {
  int count = 0;
  for (const FrameItem& item : frame.items) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    count += rect != nullptr && rect->fill == kLightTheme.scrim ? 1 : 0;
  }
  return count;
}

// Returns the panel of the dialog that is painted last.
Rect Panel(const Frame& frame) {
  Rect panel{};
  for (const FrameItem& item : frame.items) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    if (rect != nullptr && rect->radius == style::kDialogRadius) {
      panel = rect->rect;
    }
  }
  return panel;
}

// A button below, "a", "b", and a dialog with "x" and "y".
struct Simple {
  Log log;
  Signal<bool> open{false};
  Control* a = nullptr;
  Control* b = nullptr;
  Control* x = nullptr;
  Control* y = nullptr;
  int built = 0;
  TestWindow window{
    Column({}, Recorder(log, "a", &a), Recorder(log, "b", &b), Dialog({.open = open}, [this] {
             ++built;
             return Column({}, Recorder(log, "x", &x), Recorder(log, "y", &y));
           }))};

  Simple() {
    window.root.OnFocusChange(true);
    Paint(window);
  }

  void Open() {
    open.set(true);
    Paint(window);
    log.clear();
  }
};

TEST_CASE("the content of a dialog without padding fills the panel") {
  Probed content(300, 100);
  const Probe* inner = content.probe;
  std::optional<Element> element(std::move(content.element));
  TestWindow window(
    Dialog({.open = Signal(true), .padding = 0}, [&element] { return std::move(*element); }));
  const Rect panel = Panel(Paint(window));
  CHECK(panel == Rect{50, 100, 300, 100});
  CHECK(inner->bounds() == panel);
}

TEST_CASE("a dialog takes no room, and leaves no gap in a Column") {
  const Signal<bool> open{false};
  Probed first(10, 10);
  Probed second(10, 10);
  Probe* below = second.probe;
  TestWindow window(Column({.gap = 8}, std::move(first.element),
                           Dialog({.open = open}, [] { return Probed(10, 10).element; }),
                           std::move(second.element)));
  Paint(window);
  CHECK(below->bounds().y == 18);
  open.set(true);
  Paint(window);
  CHECK(below->bounds().y == 18);
}

TEST_CASE("the content of a dialog is built each time it opens and destroyed when it closes") {
  Simple s;
  CHECK(s.built == 0);
  s.Open();
  CHECK(s.built == 1);
  s.open.set(false);
  CHECK(Scrims(Paint(s.window)) == 0);
  s.Open();
  CHECK(s.built == 2);
}

TEST_CASE("a dialog is a panel in the middle of the window, above a scrim") {
  const Signal<bool> open{true};
  Probed content(100, 50);
  Probe* probe = content.probe;
  TestWindow window(Dialog({.open = open}, [&content] { return std::move(content.element); }));
  const Frame frame = Paint(window);
  CHECK(Scrims(frame) == 1);
  const Rect panel = Panel(frame);
  CHECK(panel.width == style::kDialogMinWidth);
  CHECK(panel.height == 50 + (2 * kPadding));
  CHECK(panel.x == (kWidth - panel.width) / 2);
  CHECK(panel.y == (kHeight - panel.height) / 2);
  CHECK(probe->bounds().x == panel.x + kPadding);
  CHECK(probe->bounds().width == panel.width - (2 * kPadding));

  // Smaller than the minimum width and the content: the margin stays.
  const Frame small = window.Paint(200, 60);
  CHECK(Panel(small) == Rect{.x = style::kDialogMargin,
                             .y = style::kDialogMargin,
                             .width = 200 - (2 * style::kDialogMargin),
                             .height = 60 - (2 * style::kDialogMargin)});
}

TEST_CASE("a dialog shows its title, unless it is empty") {
  const Signal<std::string> title{std::string("Title")};
  const Signal<bool> open{true};
  Probed content(10, 50);
  Probe* probe = content.probe;
  TestWindow window(
    Dialog({.open = open, .title = title}, [&content] { return std::move(content.element); }));
  Frame frame = Paint(window);
  CHECK(Runs(frame).size() == 1);
  CHECK(probe->bounds().y > Panel(frame).y + kPadding + style::kDialogGap);
  title.set("");
  frame = Paint(window);
  CHECK(Runs(frame).empty());
  CHECK(probe->bounds().y == Panel(frame).y + kPadding);
}

TEST_CASE("a Scroll in a dialog gets the height that is left") {
  const Signal<bool> open{true};
  Control* button = nullptr;
  Log log;
  TestWindow window(Dialog({.open = open}, [&] {
    return Column({}, Grow(Scroll(Probed(10, 1000).element)), Recorder(log, "ok", &button));
  }));
  const Rect panel = Panel(Paint(window));
  CHECK(button->bounds().y + button->bounds().height == panel.y + panel.height - kPadding);
}

TEST_CASE("nothing below a dialog gets the pointer or the wheel") {
  Simple s;
  s.a->shape = CursorShape::kText;
  Send(s.window, PointerAction::kMove, 5, 5);
  CHECK(s.window.host.cursors.back() == CursorShape::kText);
  s.log.clear();
  s.open.set(true);
  // At once, before the next frame.
  CHECK(s.log == Log{"a out"});
  CHECK(s.window.host.cursors.back() == CursorShape::kDefault);
  Paint(s.window);
  s.log.clear();
  Send(s.window, PointerAction::kMove, 6, 6);
  Press(s.window, 6, 6);
  Release(s.window, 6, 6);
  CHECK(s.log.empty());
  CHECK(s.window.host.cursors.back() == CursorShape::kDefault);
}

TEST_CASE("the wheel only scrolls the dialog") {
  const Signal<bool> open{false};
  Probed content(10, 1000);
  Probe* probe = content.probe;
  TestWindow window(Column({}, Grow(Scroll(std::move(content.element))),
                           Dialog({.open = open}, [] { return Probed(10, 10).element; })));
  Paint(window);
  open.set(true);
  Paint(window);
  window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 50}});
  open.set(false);
  Paint(window);
  CHECK(probe->ToWindow({.x = 0, .y = 0}).y == 0);
}

TEST_CASE("a press below is cancelled when a dialog opens") {
  Simple s;
  Press(s.window, 5, 5);
  s.log.clear();
  s.open.set(true);
  CHECK(Has(s.log, "a leave"));
  Paint(s.window);
  s.log.clear();
  Release(s.window, 5, 5);
  CHECK_FALSE(Has(s.log, "a release"));
}

TEST_CASE("opening focuses the first widget, and closing gives the focus back") {
  Simple s;
  Tab(s.window);
  Tab(s.window);
  CHECK(s.b->HasFocusWithin());
  s.log.clear();
  s.open.set(true);
  // At once, so that no key reaches it.
  CHECK(s.log == Log{"b blur"});
  Paint(s.window);
  CHECK(s.log == Log{"b blur", "x ring"});
  s.log.clear();
  s.open.set(false);
  CHECK(Has(s.log, "b ring"));
}

TEST_CASE("after the pointer, the focus of a dialog has no ring") {
  Simple s;
  Press(s.window, 5, 25);
  Release(s.window, 5, 25);
  s.log.clear();
  s.open.set(true);
  Paint(s.window);
  CHECK(Has(s.log, "x focus"));
  s.log.clear();
  s.open.set(false);
  CHECK(Has(s.log, "b focus"));
}

TEST_CASE("Tab stays in the dialog") {
  Simple s;
  s.Open();
  Tab(s.window);
  CHECK(s.y->HasFocusWithin());
  Tab(s.window);
  CHECK(s.x->HasFocusWithin());
  Down(s.window, Key::kTab, {.shift = true});
  CHECK(s.y->HasFocusWithin());
}

TEST_CASE("Tab goes on from the widget that had the focus if it cannot take it back") {
  Simple s;
  Tab(s.window);
  s.Open();
  s.a->can_focus = false;
  s.open.set(false);
  Paint(s.window);
  CHECK_FALSE(s.a->HasFocusWithin());
  Tab(s.window);
  CHECK(s.b->HasFocusWithin());
}

TEST_CASE("a focus that was lost before the dialog is still lost after it") {
  Simple s;
  Tab(s.window);
  s.a->DropInput();
  s.Open();
  s.open.set(false);
  CHECK_FALSE(s.a->HasFocusWithin());
  Tab(s.window);
  CHECK(s.b->HasFocusWithin());
}

TEST_CASE("Escape closes a dialog, also when nothing in it has the focus") {
  Simple s;
  s.open.set(true);
  // Before the first frame.
  Escape(s.window);
  CHECK_FALSE(s.open.Peek());
  s.Open();
  const Rect panel = Panel(Paint(s.window));
  // On the padding of the panel.
  Press(s.window, panel.x + 2, panel.y + 2);
  Release(s.window, panel.x + 2, panel.y + 2);
  CHECK_FALSE(s.x->HasFocusWithin());
  Down(s.window, Key::kEscape, {.control = true});
  CHECK(s.open.Peek());
  Escape(s.window);
  CHECK_FALSE(s.open.Peek());
}

TEST_CASE("a widget that uses Escape comes before the dialog") {
  Simple s;
  s.Open();
  s.x->handles_keys = true;
  Escape(s.window);
  CHECK(s.open.Peek());
  CHECK(Has(s.log, "x key"));
}

TEST_CASE("a click beside the panel does nothing") {
  Simple s;
  s.Open();
  s.log.clear();
  Press(s.window, 2, 2);
  Release(s.window, 2, 2);
  CHECK(s.open.Peek());
  CHECK(s.log.empty());
  CHECK(s.x->HasFocusWithin());
}

// A dialog with a button "outer", and in it a dialog with a button "inner".
struct Nested {
  Log log;
  Signal<bool> outer{false};
  Signal<bool> inner{false};
  Control* below = nullptr;
  Control* first = nullptr;
  Control* second = nullptr;
  TestWindow window{Column(
    {}, Recorder(log, "below", &below), Dialog({.open = outer}, [this] {
      return Column({}, Recorder(log, "outer", &first),
                    Dialog({.open = inner}, [this] { return Recorder(log, "inner", &second); }));
    }))};

  Nested() {
    window.root.OnFocusChange(true);
    Paint(window);
    Tab(window);
  }
};

TEST_CASE("a dialog opened from a dialog is above it and closes first") {
  Nested n;
  n.outer.set(true);
  Paint(n.window);
  n.inner.set(true);
  CHECK(Scrims(Paint(n.window)) == 2);
  CHECK(n.second->HasFocusWithin());
  Escape(n.window);
  CHECK_FALSE(n.inner.Peek());
  CHECK(n.outer.Peek());
  CHECK(n.first->HasFocusWithin());
  Escape(n.window);
  CHECK_FALSE(n.outer.Peek());
  CHECK(n.below->HasFocusWithin());
}

TEST_CASE("the dialogs in a dialog go with it") {
  Nested n;
  n.outer.set(true);
  Paint(n.window);
  n.inner.set(true);
  Paint(n.window);
  n.outer.set(false);
  CHECK(Scrims(Paint(n.window)) == 0);
  CHECK(n.below->HasFocusWithin());
}

TEST_CASE("dialogs may be open from the start, before the tree has a root") {
  Log log;
  const Signal<bool> outer{true};
  const Signal<bool> inner{true};
  Control* second = nullptr;
  TestWindow window(Column({}, Recorder(log, "below"), Dialog({.open = outer}, [&] {
                             return Column({}, Recorder(log, "outer"), Dialog({.open = inner}, [&] {
                                             return Recorder(log, "inner", &second);
                                           }));
                           })));
  window.root.OnFocusChange(true);
  CHECK(Scrims(Paint(window)) == 2);
  CHECK(second->HasFocusWithin());
  Escape(window);
  CHECK_FALSE(inner.Peek());
  CHECK(outer.Peek());
  Paint(window);
  Escape(window);
  CHECK_FALSE(outer.Peek());
}

TEST_CASE("of two dialogs the one opened last is above") {
  Log log;
  const Signal<bool> first{false};
  const Signal<bool> second{false};
  Control* below = nullptr;
  Control* x = nullptr;
  Control* y = nullptr;
  TestWindow window(Column({}, Recorder(log, "below", &below),
                           Dialog({.open = first}, [&] { return Recorder(log, "x", &x); }),
                           Dialog({.open = second}, [&] { return Recorder(log, "y", &y); })));
  window.root.OnFocusChange(true);
  Paint(window);
  Tab(window);
  second.set(true);
  Paint(window);
  first.set(true);
  Paint(window);
  CHECK(x->HasFocusWithin());

  SUBCASE("the top one closes first") {
    Escape(window);
    CHECK_FALSE(first.Peek());
    CHECK(y->HasFocusWithin());
    Escape(window);
    CHECK(below->HasFocusWithin());
  }
  SUBCASE("the lower one closes first") {
    second.set(false);
    CHECK(x->HasFocusWithin());
    CHECK(Scrims(Paint(window)) == 1);
    Escape(window);
    CHECK(below->HasFocusWithin());
  }
}

TEST_CASE("closing and reopening within one batch keeps the content") {
  Simple s;
  s.Open();
  {
    const Batch batch;
    s.open.set(false);
    s.open.set(true);
  }
  CHECK(s.built == 1);
  CHECK(s.x->HasFocusWithin());
}

TEST_CASE("an effect may reopen a dialog as soon as it has closed") {
  Simple s;
  s.Open();
  bool reopen = true;
  const Effect effect([&] {
    if (!s.open.get() && std::exchange(reopen, false)) {
      s.open.set(true);
    }
  });
  Escape(s.window);
  CHECK(s.open.Peek());
  CHECK(s.built == 2);
  CHECK(Scrims(Paint(s.window)) == 1);
  CHECK(s.x->HasFocusWithin());
}

TEST_CASE("a dialog destroyed while open leaves nothing behind") {
  Log log;
  const Signal<bool> shown{true};
  const Signal<bool> open{false};
  Control* below = nullptr;
  Control* x = nullptr;
  TestWindow window(Column({}, Recorder(log, "below", &below), If(shown, [&] {
                             return Dialog({.open = open}, [&] { return Recorder(log, "x", &x); });
                           })));
  window.root.OnFocusChange(true);
  Paint(window);
  Tab(window);
  open.set(true);
  Paint(window);
  const Rect panel = Panel(Paint(window));

  // With the pointer over it, pressed, and with the focus.
  Press(window, panel.x + 20, panel.y + 20);
  CHECK(x->HasFocusWithin());
  shown.set(false);
  CHECK(below->HasFocusWithin());
  CHECK(Scrims(Paint(window)) == 0);
  log.clear();
  Release(window, panel.x + 20, panel.y + 20);
  Down(window, Key::kEnter);
  CHECK(log == Log{"below key"});
}

TEST_CASE("the focus goes nowhere if its widget leaves with the dialog") {
  Log log;
  const Signal<bool> shown{true};
  const Signal<bool> open{false};
  Control* after = nullptr;
  TestWindow window(Column({},
                           If(shown,
                              [&] {
                                return Column(
                                  {}, Recorder(log, "opener"),
                                  Dialog({.open = open}, [&] { return Recorder(log, "x"); }));
                              }),
                           Recorder(log, "after", &after)));
  window.root.OnFocusChange(true);
  Paint(window);
  Tab(window);
  open.set(true);
  Paint(window);
  log.clear();
  shown.set(false);
  CHECK_FALSE(Has(log, "opener ring"));
  Paint(window);
  Tab(window);
  CHECK(after->HasFocusWithin());
}

TEST_CASE("a dialog in a row of a For goes with the row") {
  Log log;
  const Signal<std::vector<int>> items{std::vector<int>{1, 2}};
  const Signal<bool> open{true};
  TestWindow window(Column(
    {}, For(
          items, [](int item) { return item; },
          [&](const Signal<int>& item) {
            return item.Peek() == 1 ? Dialog({.open = open}, [&] { return Recorder(log, "x"); })
                                    : Text("2");
          })));
  CHECK(Scrims(Paint(window)) == 1);
  items.set({2});
  CHECK(Scrims(Paint(window)) == 0);
  items.set({2, 1});
  CHECK(Scrims(Paint(window)) == 1);
}

TEST_CASE("what is swiped open in a dialog is forgotten when the dialog goes with its owner") {
  Log log;
  const Signal<bool> shown{true};
  const Signal<bool> open{false};
  TestWindow window(Column({}, If(shown, [&] {
                             return Dialog({.open = open}, [&] {
                               return Swipeable({.trailing = {{.label = "Trash"}}},
                                                Recorder(log, "x"));
                             });
                           })));
  window.root.OnFocusChange(true);
  Paint(window);
  open.set(true);
  const Rect panel = Panel(Paint(window));
  const Point row{.x = panel.x + 20, .y = panel.y + 20};
  window.root.OnScroll({.position = row, .delta = {.x = 100}, .fingers = true});
  window.root.OnScroll({.position = row, .fingers = true, .lifted = true});
  Paint(window);

  shown.set(false);
  CHECK(Scrims(Paint(window)) == 0);
  // Nothing is left to be closed.
  Press(window, 10, 10);
  Release(window, 10, 10);
}

// The layer of a later row gives the focus back to what an earlier one had it on.
TEST_CASE("rows of a For that go together do not give the focus back to each other") {
  Log log;
  const Signal<std::vector<int>> items{std::vector<int>{0, 1}};
  const Signal<bool> open{false};
  Control* after = nullptr;
  TestWindow window(Column({},
                           For(
                             items, [](int item) { return item; },
                             [&](const Signal<int>& item) {
                               return item.Peek() == 0 ? Recorder(log, "first")
                                                       : Dialog({.open = open},
                                                                [&] { return Recorder(log, "x"); });
                             }),
                           Recorder(log, "after", &after)));
  window.root.OnFocusChange(true);
  Paint(window);
  Tab(window);
  open.set(true);
  Paint(window);
  log.clear();

  items.set({});
  CHECK_FALSE(Has(log, "first ring"));
  CHECK(Scrims(Paint(window)) == 0);
  Tab(window);
  CHECK(after->HasFocusWithin());
}

TEST_CASE("rows of a ListView that go together do not give the focus back to each other") {
  Log log;
  const Signal<std::vector<int>> numbers{std::vector<int>{0, 1}};
  const Signal<bool> open{false};
  TestWindow window(ListView(
    numbers, [](int number) { return number; },
    [&](const Signal<int>& number) {
      return number.Peek() == 0 ? Recorder(log, "first")
                                : Dialog({.open = open}, [&] { return Recorder(log, "x"); });
    }));
  window.root.OnFocusChange(true);
  Paint(window);
  Tab(window);
  open.set(true);
  Paint(window);
  log.clear();

  numbers.set({});
  CHECK(Scrims(Paint(window)) == 0);
  CHECK_FALSE(Has(log, "first ring"));
  Tab(window);
  Down(window, Key::kEnter);
  Paint(window);
}

TEST_CASE("a dialog in a row of a ListView goes with the row, also while painting") {
  std::vector<int> numbers(100);
  std::ranges::iota(numbers, 0);
  const Signal<bool> open{true};
  TestWindow window(ListView(
    numbers, [](int number) { return number; },
    [&](const Signal<int>& number) {
      if (number.Peek() != 3) {
        return Probed(10, 20).element;
      }
      return Column({}, Probed(10, 20).element,
                    Dialog({.open = open}, [] { return Probed(10, 10).element; }));
    }));
  // Made while the list is arranged.
  CHECK(Scrims(Paint(window)) == 1);
  // Too low for the row, which then is destroyed while the list is arranged.
  CHECK(Scrims(window.Paint(kWidth, 20)) == 0);
  CHECK(Scrims(Paint(window)) == 1);
}

TEST_CASE("a row of a ListView stays while the focus is in its dialog") {
  const Signal<bool> open{false};
  std::vector<int> numbers{0, 1, 2, 3, 4, 5, 6, 7};
  Log log;
  Control* x = nullptr;
  TestWindow window(ListView(
    numbers, [](int number) { return number; },
    [&](const Signal<int>& number) {
      if (number.Peek() != 3) {
        return Probed(10, 20).element;
      }
      return Column({}, Probed(10, 20).element,
                    Dialog({.open = open}, [&] { return Recorder(log, "x", &x); }));
    }));
  Paint(window);
  open.set(true);
  Paint(window);
  CHECK(Scrims(window.Paint(kWidth, 20)) == 1);
  CHECK(x->HasFocusWithin());
}

TEST_CASE("a composition below ends when a dialog opens, and its text stays") {
  const Signal<std::string> value{std::string()};
  const Signal<bool> open{false};
  TestWindow window(Column({}, TextField({.value = value}),
                           Dialog({.open = open}, [] { return Probed(10, 10).element; })));
  window.root.OnFocusChange(true);
  Paint(window);
  Tab(window);
  window.root.OnTextInput({.preedit = "chao"});
  open.set(true);
  CHECK(window.host.text_input == nullptr);
  CHECK(value.Peek() == "chao");
  Paint(window);
  open.set(false);
  CHECK(window.host.text_input != nullptr);
}

TEST_CASE("no frame is asked for while an open dialog does not change") {
  Simple s;
  s.Open();
  const int invalidations = s.window.host.invalidations;
  Send(s.window, PointerAction::kMove, 2, 2);
  Press(s.window, 2, 2);
  Release(s.window, 2, 2);
  Paint(s.window);
  CHECK(s.window.host.invalidations == invalidations);
}

TEST_CASE("a key before the first frame of a dialog goes to its first widget") {
  const Signal<bool> open{false};
  int clicks = 0;
  TestWindow window(Dialog({.open = open}, [&clicks] {
    return Button({.label = "x", .on_click = [&clicks] { ++clicks; }});
  }));
  window.root.OnFocusChange(true);
  window.Paint(400, 300);
  open.set(true);
  Down(window, Key::kEnter);
  CHECK(clicks == 1);
}

TEST_CASE("a dialog asks before the user closes it, by Escape or a press beside it") {
  const Signal<bool> open{true};
  const Signal<bool> asking{false};
  bool closes = false;
  int asked = 0;
  int below = 0;
  bool outside = true;
  SUBCASE("which closes it") {}
  SUBCASE("which does nothing by default") { outside = false; }
  TestWindow window(Column({}, Button({.label = "below", .on_click = [&below] { ++below; }}),
                           Dialog({.open = open,
                                   .on_close =
                                     [&, asking] {
                                       ++asked;
                                       asking.set(!closes);
                                       return closes;
                                     },
                                   .close_on_press_outside = outside},
                                  [asking] {
                                    return Column({}, Text("mail"), Dialog({.open = asking}, [] {
                                                    return Text("sure?");
                                                  }));
                                  })));
  window.root.OnFocusChange(true);
  Paint(window);
  const auto press = [&window] {
    Press(window, 5, 5);
    Release(window, 5, 5);
  };
  Escape(window);
  window.root.OnKey({.key = Key::kEscape, .repeated = true});
  CHECK(asked == 1);
  CHECK(open.Peek());
  REQUIRE(asking.Peek());
  Paint(window);
  press();  // For the one on top, which has neither.
  CHECK(asking.Peek());
  CHECK(asked == 1);
  Escape(window);
  CHECK(!asking.Peek());
  CHECK(open.Peek());
  Paint(window);

  closes = true;
  press();
  CHECK(open.Peek() == !outside);
  CHECK(asked == (outside ? 2 : 1));
  CHECK(below == 0);
  Paint(window);
  open.set(false);  // The app does not ask itself.
  CHECK(asked == (outside ? 2 : 1));
}

TEST_CASE("a dialog that asks before it closes has what an input method was composing") {
  // The app may read the text itself, or what an effect has noted of it.
  for (const bool by_effect : {false, true}) {
    for (const bool by_press : {false, true}) {
      CAPTURE(by_effect);
      CAPTURE(by_press);
      const Signal<bool> open{true};
      const Signal<std::string> value{std::string()};
      bool dirty = false;
      const Effect track([&dirty, value] { dirty = !value.get().empty(); });
      TestWindow window(
        Dialog({.open = open,
                .on_close = [&dirty, by_effect,
                             value] { return by_effect ? !dirty : value.Peek().empty(); },
                .close_on_press_outside = true},
               [value] { return TextField({.value = value}); }));
      window.root.OnFocusChange(true);
      Paint(window);
      window.root.OnTextInput({.preedit = "vi\u1ec7t"});
      if (by_press) {
        Press(window, 5, 5);
      } else {
        Escape(window);
      }
      CHECK(open.Peek());
      CHECK(value.Peek() == "vi\u1ec7t");
    }
  }
}

TEST_CASE("what closes a dialog by the end of a composition does not reach what is below it") {
  for (const bool by_press : {false, true}) {
    CAPTURE(by_press);
    const Signal<bool> below{true};
    const Signal<bool> open{true};
    const Signal<std::string> value{std::string()};
    const Effect close([open, value] {
      if (!value.get().empty()) {
        open.set(false);
      }
    });
    TestWindow window(Column(
      {}, Dialog({.open = below, .close_on_press_outside = true}, [] { return Text("below"); }),
      Dialog({.open = open, .close_on_press_outside = true},
             [value] { return TextField({.value = value}); })));
    window.root.OnFocusChange(true);
    Paint(window);
    window.root.OnTextInput({.preedit = "vi\u1ec7t"});
    if (by_press) {
      ClickAt(window, 5, 5);
    } else {
      Escape(window);
    }
    CHECK(!open.Peek());
    CHECK(below.Peek());
  }
}

}  // namespace
}  // namespace mimikit
