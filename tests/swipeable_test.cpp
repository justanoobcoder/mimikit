// Swipeable, by the pointer and by fingers on a touchpad.

#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "core/accessibility.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

constexpr std::chrono::milliseconds kLong{1000};  // Longer than any animation.
constexpr float kWidth = 400;
constexpr float kHeight = 60;
constexpr Color kContent{.red = 0.5F, .green = 0.25F, .blue = 0.75F};
constexpr Color kGreen{.green = 0.5F};
constexpr Color kOrange{.red = 1, .green = 0.7F, .blue = 0.4F};
// Of an action with a short label, and where a swipe rests open with two of them.
constexpr float kSlot = style::kSwipeActionMinWidth + style::kSwipeActionGap;
constexpr float kOpen = 2 * kSlot;
constexpr float kFull = 241;  // Just far enough for letting go to run an action.

Element Colored(Element child) {
  return Box({.fill = kContent, .height = kHeight}, std::move(child));
}

SwipeOptions Actions(std::string& ran) {
  const auto action = [&ran](const std::string& name, Color color) {
    return SwipeAction{.label = name, .color = color, .on_action = [&ran, name] { ran += name; }};
  };
  return {.leading = {action("A", kGreen)}, .trailing = {action("S", kOrange), action("T", kRed)}};
}

// A window of 400 wide with what `make` returns, which holds a row in kContent.
struct SwipeWindow {
  explicit SwipeWindow(Element content) : window(std::move(content)) {
    Paint();
    window.root.OnFocusChange(true);
  }

  Frame Paint() { return window.Paint(kWidth, 200); }
  // The left edge of the row, now or once nothing moves.
  float At() { return Filled(Paint(), kContent).at(0).x; }
  float AtRest() {
    Paint();
    window.host.now += kLong;
    return At();
  }
  void Move(float x, float y = 30) { Send(window, PointerAction::kMove, x, y); }
  void Drag(float from, float to) {
    Move(from);
    Press(window, from, 30);
    Move(from + ((to - from) / 2));
    Move(to);
  }
  void Fingers(Point delta, float y = 30) {
    window.root.OnScroll({.position = {.x = 200, .y = y}, .delta = delta, .fingers = true});
  }
  void Lift(Point velocity = {}) {
    window.root.OnScroll(
      {.position = {.x = 200, .y = 30}, .fingers = true, .lifted = true, .velocity = velocity});
  }
  void OpenTrailing() {
    Fingers({.x = kOpen});
    Lift();
    REQUIRE(AtRest() == -kOpen);
  }

  TestWindow window;
};

Element Single(std::string& ran, Element child = Text("mail")) {
  return Column({}, Swipeable(Actions(ran), Colored(std::move(child))), Text("below"));
}

TEST_CASE("a row follows the pointer, and its actions grow beside it") {
  std::string ran;
  SwipeWindow row(Single(ran));
  CHECK(Filled(row.Paint(), kRed).empty());
  row.Drag(300, 300 - (kOpen / 2));
  const Frame frame = row.Paint();
  CHECK(Filled(frame, kContent).at(0).x == -kOpen / 2);
  const Rect snooze = Filled(frame, kOrange).at(0);
  const Rect trash = Filled(frame, kRed).at(0);
  CHECK(snooze.x == kWidth - (kOpen / 2) + style::kSwipeActionGap);
  CHECK(trash.x + trash.width == kWidth);
  CHECK(snooze.width == trash.width);
  CHECK(trash.width < style::kSwipeActionMinWidth);
  CHECK(trash.height == kHeight);
  CHECK(Runs(frame).size() == 4);  // With both labels.
  CHECK(row.window.host.cursors.back() == CursorShape::kGrabbing);
  CHECK(ran.empty());
}

TEST_CASE("letting go opens the row, or closes it after a short way") {
  std::string ran;
  SwipeWindow row(Single(ran));
  float to = 0;
  float rest = 0;
  SUBCASE("short") { to = 300 - (kOpen / 2) + 5; }
  SUBCASE("far") {
    to = 300 - (kOpen / 2) - 5;
    rest = -kOpen;
  }
  SUBCASE("to the other side") {
    to = 300 + (kSlot / 2) + 5;
    rest = kSlot;
  }
  row.Drag(300, to);
  Release(row.window, to, 30);
  CHECK(row.AtRest() == rest);
  CHECK(ran.empty());
}

TEST_CASE("a swipe over most of the width runs the outermost action") {
  std::string ran;
  SwipeWindow row(Single(ran));
  SUBCASE("to the left") {
    row.Drag(390, 390 - kFull);
    // It takes all the space, also before the button is up.
    CHECK(row.AtRest() == -kFull);
    CHECK(Filled(row.Paint(), kOrange).empty());
    CHECK(Filled(row.Paint(), kRed).at(0).width == kFull - style::kSwipeActionGap);
    CHECK(ran.empty());
    Release(row.window, 390 - kFull, 30);
    CHECK(ran == "T");
  }
  SUBCASE("to the right") {
    row.Drag(10, 260);
    Release(row.window, 260, 30);
    CHECK(ran == "A");
  }
  SUBCASE("not after going back") {
    row.Drag(390, 100);
    row.Move(380);
    Release(row.window, 380, 30);
    CHECK(ran.empty());
  }
  CHECK(row.AtRest() == 0);
}

TEST_CASE("a side without actions cannot be swiped to") {
  std::string ran;
  SwipeOptions options = Actions(ran);
  options.leading.clear();
  SwipeWindow row(Column({}, Swipeable(std::move(options), Colored(Text("mail")))));
  row.Drag(100, 300);
  CHECK(row.At() == 0);
  Release(row.window, 300, 30);
  // One that starts the other way stops there too.
  row.Drag(100, 60);
  CHECK(row.At() == -40);
  row.Move(300);
  CHECK(row.At() == 0);
  Release(row.window, 300, 30);
  CHECK(ran.empty());
}

TEST_CASE("a click on an action runs it and closes the row") {
  std::string ran;
  SwipeWindow row(Single(ran));
  row.OpenTrailing();
  const float x = kWidth - (kSlot * 1.5F) + style::kSwipeActionGap;
  row.Move(x);
  Press(row.window, x, 30);
  Release(row.window, x, 30);
  CHECK(ran == "S");
  CHECK(row.AtRest() == 0);
}

TEST_CASE("what is swiped gets no click, and neither does the content of an open row") {
  std::string ran;
  std::string clicked;
  SwipeWindow row(Single(
    ran, Clickable({.on_click = [&clicked] { clicked += 'c'; }}, Box({.height = 60}, Text("m")))));
  row.Drag(200, 200 - kOpen);
  Release(row.window, 200 - kOpen, 30);
  CHECK(row.AtRest() == -kOpen);
  row.Move(5);
  Press(row.window, 5, 30);
  Release(row.window, 5, 30);
  CHECK(clicked.empty());
  CHECK(row.AtRest() == 0);
  Press(row.window, 5, 30);
  Release(row.window, 5, 30);
  CHECK(clicked == "c");
}

TEST_CASE("an open row can be dragged on, but not over to the other side") {
  std::string ran;
  SwipeWindow row(Single(ran));
  row.OpenTrailing();
  row.Drag(100, 120);
  CHECK(row.At() == 20 - kOpen);
  row.Move(390);
  CHECK(row.At() == 0);
  Release(row.window, 390, 30);
  CHECK(row.AtRest() == 0);
  CHECK(ran.empty());
}

TEST_CASE("an open row closes when the user turns to something else") {
  std::string ran;
  SwipeWindow row(Single(ran));
  row.OpenTrailing();
  SUBCASE("a press elsewhere") { Press(row.window, 10, 150); }
  SUBCASE("Escape") { Down(row.window, Key::kEscape); }
  SUBCASE("the wheel") {
    row.window.root.OnScroll({.position = {.x = 10, .y = 10}, .delta = {.y = 50}, .wheel = true});
  }
  SUBCASE("fingers that scroll") { row.Fingers({.y = 20}); }
  CHECK(row.AtRest() == 0);
  CHECK(ran.empty());
}

TEST_CASE("Escape and a pointer that leaves give a swipe up") {
  std::string ran;
  SwipeWindow row(Single(ran));
  row.Drag(390, 50);
  SUBCASE("Escape") { Down(row.window, Key::kEscape); }
  SUBCASE("leave") { Send(row.window, PointerAction::kLeave, 0, 0); }
  CHECK(row.AtRest() == 0);
  Release(row.window, 50, 30);
  CHECK(ran.empty());
  CHECK(row.AtRest() == 0);
}

TEST_CASE("the wheel and other buttons do not disturb a swipe") {
  std::string ran;
  SwipeWindow row(Single(ran));
  row.OpenTrailing();
  row.Drag(100, 90);
  row.window.root.OnScroll({.position = {.x = 90, .y = 30}, .delta = {.y = 50}, .wheel = true});
  Send(row.window, PointerAction::kPress, 90, 30, PointerButton::kSecondary);
  Send(row.window, PointerAction::kRelease, 90, 30, PointerButton::kSecondary);
  CHECK(row.At() == -kOpen - 10);
  Release(row.window, 90, 30);
  CHECK(row.AtRest() == -kOpen);
  // It is still known to be open.
  Down(row.window, Key::kEscape);
  CHECK(row.AtRest() == 0);
}

TEST_CASE("fingers on the touchpad swipe until they are lifted") {
  std::string ran;
  SwipeWindow row(Single(ran));
  row.Fingers({.x = 2});
  CHECK(row.At() == 0);
  row.Fingers({.x = 8, .y = 1});
  CHECK(row.At() == -10);
  // Straying up and down does not end it.
  row.Fingers({.x = 20, .y = 60});
  CHECK(row.At() == -30);
  SUBCASE("resting") {
    row.Lift();
    CHECK(row.AtRest() == 0);
  }
  SUBCASE("with a flick") {
    row.Lift({.x = 900});
    CHECK(row.AtRest() == -kOpen);
    row.Fingers({.x = -10});
    row.Lift({.x = -900});
    CHECK(row.AtRest() == 0);
  }
  SUBCASE("far") {
    row.Fingers({.x = 250});
    CHECK(ran.empty());
    row.Lift();
    CHECK(ran == "T");
  }
  SUBCASE("a press") {
    Press(row.window, 200, 30);
    CHECK(row.AtRest() == 0);
    row.Lift();
  }
}

TEST_CASE("slow fingers take an open row on from where it is") {
  std::string ran;
  SwipeWindow row(Single(ran));
  row.OpenTrailing();
  for (int i = 0; i < 4; ++i) {
    row.Fingers({.x = -1});
    row.window.host.now += std::chrono::milliseconds(100);
    row.Paint();
  }
  CHECK(row.At() == 4 - kOpen);
  row.Fingers({.x = -300});
  CHECK(row.At() == 0);
}

TEST_CASE("the first bit of the way of fingers that scroll is not lost") {
  std::string ran;
  SwipeWindow row(Scroll(Column({}, Swipeable(Actions(ran), Colored(Text("mail"))),
                                Box({.height = 400}, Text("below")))));
  const auto top = [&row] { return Filled(row.Paint(), kContent).at(0).y; };
  row.Fingers({.y = 2});
  CHECK(top() == 0);
  row.Fingers({.y = 2});
  CHECK(top() == -4);
  row.Lift();
  row.Fingers({.y = 1});
  row.Lift();
  CHECK(top() == -5);
}

TEST_CASE("fingers that went past the end come back from there, and draw nothing beyond") {
  std::string ran;
  SwipeWindow row(Single(ran));
  row.Fingers({.x = 900});
  row.Paint();
  row.window.host.now += kLong;
  row.Paint();
  row.window.host.invalidations = 0;
  row.Fingers({.x = 50});
  CHECK(row.window.host.invalidations == 0);
  row.Fingers({.x = -300});
  CHECK(row.At() == -100);
}

TEST_CASE("a flick back gives the action up") {
  std::string ran;
  SwipeWindow row(Single(ran));
  row.Fingers({.x = 340});
  row.Fingers({.x = -60});
  row.Lift({.x = -2000});
  CHECK(ran.empty());
  CHECK(row.AtRest() == 0);
}

TEST_CASE("a second click on an action hits nothing while the row closes") {
  std::string ran;
  SwipeWindow row(Single(ran));
  row.OpenTrailing();
  row.Move(390);
  for (int i = 0; i < 2; ++i) {
    Press(row.window, 340, 30);
    Release(row.window, 340, 30);
    row.window.host.now += std::chrono::milliseconds(60);
    row.Paint();
  }
  CHECK(ran == "T");
}

TEST_CASE("a touch without a movement leaves an open row open") {
  std::string ran;
  SwipeWindow row(Single(ran));
  row.OpenTrailing();
  row.Fingers({.x = 1});
  row.Lift();
  CHECK(row.AtRest() == -kOpen);
}

TEST_CASE("a row that closed under a resting pointer has the pointer again") {
  std::string ran;
  SwipeWindow row(Single(ran, Clickable({}, Box({.height = kHeight}, Text("m")))));
  row.Move(5);
  REQUIRE(row.window.host.cursors.back() == CursorShape::kPointer);
  row.Fingers({.x = 20});
  row.Paint();
  REQUIRE(row.window.host.cursors.back() == CursorShape::kGrabbing);
  row.Lift();
  // Only the frames that are asked for.
  int frames = 0;
  while (std::exchange(row.window.host.invalidations, 0) > 0 && frames < 100) {
    row.window.host.now += std::chrono::milliseconds(16);
    row.Paint();
    ++frames;
  }
  CHECK(frames < 100);
  CHECK(row.window.host.cursors.back() == CursorShape::kPointer);
}

TEST_CASE("a layout does not cut the opening short") {
  std::string ran;
  const Signal<std::string> text("mail");
  SwipeWindow row(Single(ran, Text(text)));
  row.Fingers({.x = kOpen - 40});
  row.Lift();
  text.set("other mail");
  CHECK(row.At() == 40 - kOpen);
  CHECK(row.AtRest() == -kOpen);
}

TEST_CASE("an action shows what fits of its label and icon") {
  const float height = 24;
  SwipeAction action{.label = "Trash", .color = kRed};
  std::size_t labels = 1;
  SUBCASE("a label alone") {}
  SUBCASE("not a label below an icon") {
    action.icon = ImageSource::Bytes("<svg/>");
    labels = 0;
  }
  SwipeWindow row(Column(
    {}, Swipeable({.trailing = {action}}, Box({.fill = kContent, .height = height}, Text("")))));
  row.Fingers({.x = kSlot}, 10);
  const std::vector<GlyphRun> runs = Runs(row.Paint());
  CHECK(runs.size() == labels);
}

TEST_CASE("showing what is in a swiped row scrolls to it") {
  std::string ran;
  std::string clicked;
  SwipeWindow row(Scroll(Column(
    {}, Box({.height = 600}, Text("above")),
    Swipeable(Actions(ran),
              Colored(Button({.label = "in it", .on_click = [&clicked] { clicked += 'c'; }}))),
    Box({.height = 600}, Text("below")))));
  SUBCASE("the focus") {
    Down(row.window, Key::kTab);
    row.Paint();
    CHECK(Filled(row.Paint(), kContent).at(0).y > 0);
    // The focus closes the row that hides it.
    row.window.root.OnScroll(
      {.position = {.x = 200, .y = 190}, .delta = {.x = kOpen}, .fingers = true});
    row.Lift();
    row.AtRest();
    REQUIRE(row.At() == -kOpen);
    Down(row.window, Key::kTab);
    CHECK(row.AtRest() == 0);
  }
  SUBCASE("an action") {
    for (const AccessibleNode& node : row.window.root.GetAccessibleTree().nodes) {
      if (node.name == "T") {
        row.window.root.Perform(node.id, {.kind = AccessibleAction::Kind::kScrollTo});
      }
    }
    row.Paint();
    const std::vector<Rect> shown = Filled(row.Paint(), kContent);
    REQUIRE(shown.size() == 1);
    CHECK(shown[0].y >= 0);
    CHECK(shown[0].y < 200);
  }
}

TEST_CASE("fingers that started to scroll do not swipe before they are lifted") {
  std::string ran;
  SwipeWindow row(Single(ran));
  row.Fingers({.y = 10});
  row.Fingers({.x = 50});
  CHECK(row.At() == 0);
  row.Lift();
  row.Fingers({.x = 50});
  CHECK(row.At() == -50);
}

TEST_CASE("a drag up or down, or on what uses drags itself, does not swipe") {
  std::string ran;
  const Signal<double> value(0);
  const bool slider = [] {
    bool is = false;
    SUBCASE("down") {}
    SUBCASE("slider") { is = true; }
    return is;
  }();
  SwipeWindow row(Single(ran, slider ? Slider({.value = value}) : Text("mail")));
  Press(row.window, 100, 10);
  row.Move(slider ? 300 : 105, slider ? 10 : 20);
  row.Move(300, 20);
  CHECK(row.At() == 0);
  CHECK((value.Peek() > 0) == slider);
}

// Rows "a", "b" and "c" in a ListView.
struct SwipeList {
  Element Make() {
    return ListView(
      names, [](const std::string& name) { return name; },
      [this](const Signal<std::string>& row) {
        const std::string name = row.Peek();
        SwipeOptions options;
        options.trailing.push_back(
          {.label = "Trash", .color = kRed, .on_action = [this, name] {
             names.Update([&name](std::vector<std::string>& all) { std::erase(all, name); });
           }});
        return Swipeable(std::move(options), Colored(Text(name)));
      },
      {.selected = selected});
  }

  Signal<std::vector<std::string>> names{std::vector<std::string>{"a", "b", "c"}};
  Signal<std::optional<std::string>> selected{std::nullopt};
};

TEST_CASE("the rows of a ListView are swiped, one open at a time") {
  SwipeList list;
  SwipeWindow rows(list.Make());
  rows.Fingers({.x = kSlot});
  rows.Lift();
  CHECK(rows.AtRest() == -kSlot);
  CHECK_FALSE(list.selected.Peek());
  // A press on the open one only closes it.
  rows.Move(20);
  Press(rows.window, 20, 30);
  Release(rows.window, 20, 30);
  CHECK(rows.AtRest() == 0);
  CHECK_FALSE(list.selected.Peek());

  rows.Fingers({.x = kSlot});
  rows.Lift();
  rows.AtRest();
  rows.Fingers({.x = kSlot}, 90);
  rows.Lift();
  rows.AtRest();
  const std::vector<Rect> places = Filled(rows.Paint(), kContent);
  CHECK(places.at(0).x == 0);
  CHECK(places.at(1).x == -kSlot);
}

TEST_CASE("an action may remove its row") {
  SwipeList list;
  SwipeWindow rows(list.Make());
  SUBCASE("by a swipe") {
    rows.Drag(390, 50);
    Release(rows.window, 50, 30);
  }
  SUBCASE("by fingers") {
    rows.Fingers({.x = 300});
    rows.Lift();
  }
  SUBCASE("by a click") {
    rows.Fingers({.x = kSlot});
    rows.Lift();
    rows.AtRest();
    rows.Move(390);
    Press(rows.window, 390, 30);
    Release(rows.window, 390, 30);
  }
  CHECK(list.names.Peek() == std::vector<std::string>{"b", "c"});
  CHECK(rows.AtRest() == 0);
  // Nothing is left of it that a key could reach.
  Down(rows.window, Key::kEscape);
}

TEST_CASE("a row may go during its swipe") {
  SwipeList list;
  SwipeWindow rows(list.Make());
  const bool fingers = [] {
    bool is = false;
    SUBCASE("pointer") {}
    SUBCASE("fingers") { is = true; }
    return is;
  }();
  if (fingers) {
    rows.Fingers({.x = 50});
  } else {
    rows.Drag(300, 200);
  }
  list.names.set({"b", "c"});
  CHECK(rows.At() == 0);
  rows.Fingers({.x = 50});
  rows.Move(100);
  Release(rows.window, 100, 30);
  rows.Lift();
  CHECK(list.names.Peek().size() == 2);
}

TEST_CASE("a closed row draws nothing more than its content, and rests") {
  std::string ran;
  SwipeWindow row(Single(ran));
  TestWindow plain(Column({}, Colored(Text("mail")), Text("below")));
  CHECK(row.Paint().items.size() == plain.Paint(kWidth, 200).items.size());
  row.OpenTrailing();
  row.Paint();
  row.window.host.invalidations = 0;
  row.Paint();
  CHECK(row.window.host.invalidations == 0);
}

TEST_CASE("less motion opens and closes a row at once") {
  std::string ran;
  SwipeWindow row(Single(ran));
  row.window.root.set_reduced_motion(true);
  row.Fingers({.x = kOpen - 10});
  row.Lift();
  CHECK(row.At() == -kOpen);
}

TEST_CASE("assistive technology finds the actions of a closed row, which take no focus") {
  std::string ran;
  SwipeWindow row(Single(ran));
  int found = 0;
  for (const AccessibleNode& node : row.window.root.GetAccessibleTree().nodes) {
    if (node.role == Role::kButton && node.name == "T") {
      ++found;
      CHECK_FALSE(node.states.visible);
      CHECK_FALSE(node.states.focusable);
      CHECK(row.window.root.Perform(node.id, {.kind = AccessibleAction::Kind::kClick}));
    }
  }
  CHECK(found == 1);
  CHECK(ran == "T");
  Down(row.window, Key::kTab);
  Down(row.window, Key::kSpace);
  CHECK(ran == "T");
}

TEST_CASE("a row that was open while it had no width comes back closed") {
  std::string ran;
  SwipeWindow row(Single(ran));
  row.Drag(100, 100 + kSlot);
  Release(row.window, 100 + kSlot, 30);
  REQUIRE(row.AtRest() == kSlot);
  row.window.Paint(0, 200);
  row.window.host.now += kLong;
  row.window.Paint(0, 200);
  CHECK(row.AtRest() == 0);
  CHECK(Filled(row.Paint(), kOrange).empty());
  CHECK(Filled(row.Paint(), kRed).empty());
}

TEST_CASE("a swipe over the whole width does not run an action without full_swipe") {
  std::string ran;
  SwipeOptions options = Actions(ran);
  options.trailing.back().full_swipe = false;
  SwipeWindow row(Column({}, Swipeable(std::move(options), Colored(Text("mail")))));
  bool fingers = false;
  SUBCASE("by the pointer") { row.Drag(390, 390 - kOpen - 40); }
  SUBCASE("by fingers") {
    fingers = true;
    row.Fingers({.x = kOpen + 40});
  }
  // Half of what it gives.
  CHECK(row.At() == doctest::Approx(-kOpen - 20));
  if (fingers) {
    row.Fingers({.x = 1000});
    row.Lift();
  } else {
    row.Move(0);
    Release(row.window, 0, 30);
  }
  CHECK(ran.empty());
  CHECK(row.AtRest() == -kOpen);
}

TEST_CASE("the action of a swipe sees what an input method was composing") {
  const Signal<std::string> value{std::string()};
  std::string seen;
  const SwipeAction action{
    .label = "T", .color = kRed, .on_action = [&seen, value] { seen = value.Peek(); }};
  SwipeWindow row(Column({}, Swipeable({.trailing = {action}}, Colored(Text("mail"))),
                         TextField({.value = value})));
  Down(row.window, Key::kTab);
  while (row.window.host.text_input == nullptr) {
    Down(row.window, Key::kTab);
  }
  SUBCASE("over the whole width") {
    row.window.root.OnTextInput({.preedit = "vi\u1ec7t"});
    row.Fingers({.x = kFull});
    row.Lift();
  }
  SUBCASE("by its button") {
    row.Fingers({.x = kOpen});
    row.Lift();
    row.AtRest();
    row.window.root.OnTextInput({.preedit = "vi\u1ec7t"});
    ClickAt(row.window, kWidth - 5, 5);
  }
  CHECK(seen == "vi\u1ec7t");
}

TEST_CASE("the other side of a row without full_swipe runs its action all the same") {
  std::string ran;
  SwipeOptions options = Actions(ran);
  options.trailing.back().full_swipe = false;
  SwipeWindow row(Column({}, Swipeable(std::move(options), Colored(Text("mail")))));
  row.Drag(10, 10 + kFull);
  Release(row.window, 10 + kFull, 30);
  CHECK(ran == "A");
}

TEST_CASE("without by_pointer only fingers swipe") {
  std::string ran;
  const Signal<bool> by_pointer{false};
  SwipeOptions options = Actions(ran);
  options.by_pointer = by_pointer;
  SwipeWindow row(Column({}, Swipeable(std::move(options), Colored(Text("mail")))));
  row.Drag(300, 200);
  CHECK(row.At() == 0);
  Release(row.window, 200, 30);
  row.OpenTrailing();
  row.Fingers({.x = -kOpen});
  row.Lift();
  REQUIRE(row.AtRest() == 0);
  by_pointer.set(true);
  row.Drag(300, 200);
  CHECK(row.At() == -100);
}

TEST_CASE("a row that springs back is taken on from where it is") {
  std::string ran;
  SwipeOptions options = Actions(ran);
  options.trailing.back().full_swipe = false;
  SwipeWindow row(Column({}, Swipeable(std::move(options), Colored(Text("mail")))));
  row.Fingers({.x = kOpen + 40});
  const float before = row.At();
  row.Lift();
  row.Fingers({.x = 20});
  CHECK(row.At() < before);
}

TEST_CASE("an open row that a Show hides is closed when it is back") {
  std::string ran;
  const Signal<bool> shown{true};
  SwipeWindow row(
    Column({}, Show(shown, Swipeable(Actions(ran), Colored(Text("mail")))), Text("below")));
  row.OpenTrailing();
  shown.set(false);
  row.Paint();
  shown.set(true);
  CHECK(row.AtRest() == 0);
}

}  // namespace
}  // namespace mimikit
