// SidePanel: docked, hidden, and floating over the content.

#include <algorithm>
#include <chrono>
#include <memory>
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

constexpr float kWidth = 400;
constexpr float kHeight = 300;
constexpr float kSize = 100;  // Of the panel.
constexpr float kLine = style::kSeparatorWidth;
constexpr float kMargin = style::kFloatingPanelMargin;
constexpr std::chrono::milliseconds kLong{1000};  // Longer than any animation or delay.
constexpr Color kGreen{.green = 0.5F};
constexpr Color kFill{.red = 0.5F, .green = 0.25F, .blue = 0.75F};
constexpr Rect kAll{.width = kWidth, .height = kHeight};

struct PanelWindow {
  PanelWindow(PanelSide side, bool docked, Element panel, Element content)
      : pinned(docked),
        window(SidePanel({.pinned = pinned, .side = side, .fill = kFill}, std::move(panel),
                         Box({.fill = kGreen}, std::move(content)))) {
    window.root.OnFocusChange(true);
    Paint();
  }
  explicit PanelWindow(PanelSide side, bool docked = false)
      : PanelWindow(side, docked, Box({.width = kSize, .height = kSize}, Text("")), Text("")) {}

  Frame Paint() { return window.Paint(kWidth, kHeight); }
  Frame AtRest() {
    Paint();
    window.host.now += kLong;
    Paint();  // The end of a delay may start an animation.
    window.host.now += kLong;
    return Paint();
  }
  bool Shown() { return !Filled(AtRest(), kFill).empty(); }
  Rect Panel() { return Filled(AtRest(), kFill).at(0); }
  Rect Content() { return Filled(AtRest(), kGreen).at(0); }
  void Move(float x, float y) { Send(window, PointerAction::kMove, x, y); }

  Signal<bool> pinned;
  TestWindow window;
};

struct SideCase {
  PanelSide side = PanelSide::kLeft;
  Rect docked{};
  Rect content{};
  Rect floating{};
  Point edge{};
};

TEST_CASE("a panel is docked at each side, or floats there while the pointer is") {
  constexpr float kRest = kWidth - kSize - kLine;
  constexpr float kRestDown = kHeight - kSize - kLine;
  constexpr float kAcross = kWidth - (2 * kMargin);
  constexpr float kDown = kHeight - (2 * kMargin);
  const std::vector<SideCase> cases{
    {.side = PanelSide::kLeft,
     .docked = {.width = kSize, .height = kHeight},
     .content = {.x = kSize + kLine, .width = kRest, .height = kHeight},
     .floating = {.x = kMargin, .y = kMargin, .width = kSize, .height = kDown},
     .edge = {.x = 2, .y = 150}},
    {.side = PanelSide::kRight,
     .docked = {.x = kWidth - kSize, .width = kSize, .height = kHeight},
     .content = {.width = kRest, .height = kHeight},
     .floating = {.x = kWidth - kSize - kMargin, .y = kMargin, .width = kSize, .height = kDown},
     .edge = {.x = kWidth - 2, .y = 150}},
    {.side = PanelSide::kTop,
     .docked = {.width = kWidth, .height = kSize},
     .content = {.y = kSize + kLine, .width = kWidth, .height = kRestDown},
     .floating = {.x = kMargin, .y = kMargin, .width = kAcross, .height = kSize},
     .edge = {.x = 200, .y = 2}},
    {.side = PanelSide::kBottom,
     .docked = {.y = kHeight - kSize, .width = kWidth, .height = kSize},
     .content = {.width = kWidth, .height = kRestDown},
     .floating = {.x = kMargin, .y = kHeight - kSize - kMargin, .width = kAcross, .height = kSize},
     .edge = {.x = 200, .y = kHeight - 2}},
  };
  for (const SideCase& expected : cases) {
    CAPTURE(static_cast<int>(expected.side));
    PanelWindow panel(expected.side, true);
    CHECK(panel.Panel() == expected.docked);
    CHECK(panel.Content() == expected.content);
    panel.pinned.set(false);
    CHECK_FALSE(panel.Shown());
    CHECK(panel.Content() == kAll);
    panel.Move(200, 150);
    CHECK_FALSE(panel.Shown());
    panel.Move(expected.edge.x, expected.edge.y);
    CHECK(panel.Panel() == expected.floating);
    CHECK(panel.Content() == kAll);
    panel.Move(200, 150);
    CHECK_FALSE(panel.Shown());
  }
}

TEST_CASE("it slides, and then rests without a frame") {
  PanelWindow panel(PanelSide::kLeft);
  panel.Move(2, 150);
  panel.Paint();
  panel.window.host.now += std::chrono::milliseconds(50);
  const float between = Filled(panel.Paint(), kFill).at(0).x;
  CHECK(between > -kSize);
  CHECK(between < kMargin);
  CHECK(panel.Panel().x == kMargin);
  const int before = panel.window.host.invalidations;
  panel.Paint();
  CHECK(panel.window.host.invalidations == before);
}

TEST_CASE("it bounces as it comes out, but not where it is docked or hides") {
  PanelWindow panel(PanelSide::kLeft);
  // The furthest place of the panel to the right while it slides.
  const auto furthest = [&panel] {
    float most = -kWidth;
    for (int i = 0; i < 40; ++i) {
      for (const Rect& rect : Filled(panel.Paint(), kFill)) {
        most = std::max(most, rect.x);
      }
      panel.window.host.now += std::chrono::milliseconds(10);
    }
    return most;
  };
  SUBCASE("it comes out, and hides") {
    panel.Move(2, 150);
    const float most = furthest();
    CHECK(most > kMargin + 1);
    CHECK(most < 2 * kMargin);
    CHECK(panel.Panel().x == kMargin);
    panel.Move(200, 150);
    CHECK(furthest() == kMargin);
    CHECK_FALSE(panel.Shown());
  }
  SUBCASE("it is docked") {
    panel.pinned.set(true);
    CHECK(furthest() == 0);
  }
  SUBCASE("it is docked while it bounces") {
    panel.Move(2, 150);
    panel.Paint();
    panel.window.host.now += std::chrono::milliseconds(170);
    REQUIRE(Filled(panel.Paint(), kFill).at(0).x > kMargin);
    panel.pinned.set(true);
    CHECK(furthest() == 0);
  }
}

TEST_CASE("it bounces away from each side, and a large one no further than its margin") {
  struct BounceCase {
    PanelSide side = PanelSide::kLeft;
    float size = kSize;
    Point edge{};
  };
  const std::vector<BounceCase> cases{
    {.side = PanelSide::kLeft, .edge = {.x = 2, .y = 150}},
    {.side = PanelSide::kRight, .edge = {.x = kWidth - 2, .y = 150}},
    {.side = PanelSide::kTop, .edge = {.x = 200, .y = 2}},
    {.side = PanelSide::kBottom, .edge = {.x = 200, .y = kHeight - 2}},
    {.side = PanelSide::kLeft, .size = kWidth - (2 * kMargin), .edge = {.x = 2, .y = 150}},
  };
  for (const BounceCase& bounce : cases) {
    CAPTURE(static_cast<int>(bounce.side));
    CAPTURE(bounce.size);
    PanelWindow panel(bounce.side, false,
                      Box({.width = bounce.size, .height = bounce.size}, Text("")), Text(""));
    // How far the panel is from its edge.
    const auto gap = [&bounce](const Rect& rect) {
      switch (bounce.side) {
        case PanelSide::kLeft:
          return rect.x;
        case PanelSide::kRight:
          return kWidth - rect.x - rect.width;
        case PanelSide::kTop:
          return rect.y;
        case PanelSide::kBottom:
          return kHeight - rect.y - rect.height;
      }
      return 0.0F;
    };
    panel.Move(bounce.edge.x, bounce.edge.y);
    float most = 0;
    for (int i = 0; i < 40; ++i) {
      for (const Rect& rect : Filled(panel.Paint(), kFill)) {
        most = std::max(most, gap(rect));
      }
      panel.window.host.now += std::chrono::milliseconds(10);
    }
    CHECK(most > kMargin + 1);
    CHECK(most <= 2 * kMargin);  // At most as far as the other edge of the window.
    CHECK(gap(panel.Panel()) == kMargin);
  }
}

TEST_CASE("without `bounce` it stops at its place") {
  const Signal<bool> pinned{false};
  TestWindow window(SidePanel({.pinned = pinned, .fill = kFill, .bounce = false},
                              Box({.width = kSize}, Text("")), Text("")));
  window.Paint(kWidth, kHeight);
  Send(window, PointerAction::kMove, 2, 150);
  float most = -kWidth;
  for (int i = 0; i < 40; ++i) {
    for (const Rect& rect : Filled(window.Paint(kWidth, kHeight), kFill)) {
      most = std::max(most, rect.x);
    }
    window.host.now += std::chrono::milliseconds(10);
  }
  CHECK(most == kMargin);
}

TEST_CASE("it hides from where it is while it bounces") {
  PanelWindow panel(PanelSide::kLeft);
  panel.Move(2, 150);
  panel.Paint();
  panel.window.host.now += std::chrono::milliseconds(170);
  float last = Filled(panel.Paint(), kFill).at(0).x;
  REQUIRE(last > kMargin);
  panel.pinned.set(true);
  panel.pinned.set(false);  // Hides it at once, without the delay.
  for (int i = 0; i < 25; ++i) {
    for (const Rect& rect : Filled(panel.Paint(), kFill)) {
      CHECK(rect.x <= last);
      last = rect.x;
    }
    panel.window.host.now += std::chrono::milliseconds(10);
  }
  CHECK(last < 0);
  CHECK(Filled(panel.Paint(), kFill).empty());
}

TEST_CASE("it hides soon after the pointer left it") {
  PanelWindow panel(PanelSide::kLeft);
  panel.Move(2, 150);
  panel.AtRest();
  panel.Move(200, 150);
  panel.Paint();
  panel.window.host.now += std::chrono::milliseconds(100);
  panel.Paint();
  panel.window.host.now += std::chrono::milliseconds(50);
  CHECK(Filled(panel.Paint(), kFill).at(0).x < kMargin);
}

TEST_CASE("with less motion it is there at once") {
  PanelWindow panel(PanelSide::kLeft);
  panel.window.root.set_reduced_motion(true);
  panel.Move(2, 150);
  CHECK(Filled(panel.Paint(), kFill).at(0).x == kMargin);
}

TEST_CASE("it stays while the pointer is on it, and when that only strays from it") {
  PanelWindow panel(PanelSide::kLeft);
  panel.Move(2, 150);
  panel.Move(50, 150);
  CHECK(panel.Shown());
  panel.Move(200, 150);
  panel.Paint();
  panel.window.host.now += std::chrono::milliseconds(50);
  panel.Paint();
  panel.Move(50, 150);
  CHECK(panel.Shown());
  panel.Move(50, 2);  // Out of the window at another side.
  Send(panel.window, PointerAction::kLeave, 0, 0);
  CHECK_FALSE(panel.Shown());
}

TEST_CASE("it stays while the pointer is past its edge, until that comes back elsewhere") {
  for (const bool resizable : {false, true}) {
    CAPTURE(resizable);
    PanelWindow panel(PanelSide::kLeft);
    if (resizable) {
      panel.window.root.set_frame({.title_bar = true, .resizable = {.left = true}});
      panel.Paint();
    }
    panel.Move(8, 150);
    panel.Move(2, 150);  // With `resizable`, this is where a press resizes the window.
    CHECK(panel.Shown());
    Send(panel.window, PointerAction::kLeave, 0, 0);
    CHECK(panel.Shown());
    const int before = panel.window.host.invalidations;
    panel.Paint();
    CHECK(panel.window.host.invalidations == before);  // It waits without a frame.
    panel.Move(50, 150);
    CHECK(panel.Shown());
    Send(panel.window, PointerAction::kLeave, 0, 0);
    CHECK(panel.Shown());
    panel.Move(300, 150);
    CHECK_FALSE(panel.Shown());
  }
}

TEST_CASE("the way of the pointer tells which edge it went past near a corner") {
  PanelWindow panel(PanelSide::kLeft);
  panel.Move(2, 150);
  panel.Move(60, 25);
  bool stays = false;
  SUBCASE("to the left") {
    panel.Move(30, 25);
    stays = true;
  }
  SUBCASE("up") { panel.Move(60, 15); }
  panel.Paint();
  Send(panel.window, PointerAction::kLeave, 0, 0);
  CHECK(panel.Shown() == stays);
}

TEST_CASE("the pointer that went past its edge may come back where the panel does not see it") {
  const Signal<bool> left{true};
  const Signal<bool> right{false};
  TestWindow window(SidePanel({.pinned = left, .fill = kFill}, Box({.width = kSize}, Text("")),
                              SidePanel({.pinned = right, .side = PanelSide::kRight, .fill = kRed},
                                        Box({.width = kSize}, Text("")), Text(""))));
  const auto shown = [&window] {
    for (int i = 0; i < 2; ++i) {
      window.Paint(kWidth, kHeight);
      window.host.now += kLong;
    }
    return !Filled(window.Paint(kWidth, kHeight), kRed).empty();
  };
  window.Paint(kWidth, kHeight);
  Send(window, PointerAction::kMove, kWidth - 2, 150);
  Send(window, PointerAction::kLeave, 0, 0);
  CHECK(shown());
  // Back for less than a frame.
  Send(window, PointerAction::kMove, 20, 150);
  Send(window, PointerAction::kLeave, 0, 0);
  CHECK(shown());
  const int before = window.host.invalidations;
  Send(window, PointerAction::kMove, 20, 150);
  CHECK(window.host.invalidations == before + 1);
  CHECK_FALSE(shown());
}

TEST_CASE("a button in it hides it at once and docks it again") {
  Signal<bool> pinned{true};
  TestWindow window(SidePanel(
    {.pinned = pinned, .fill = kFill},
    Box({.width = kSize},
        Column({}, Button({.label = "x", .on_click = [pinned] { pinned.set(!pinned.Peek()); }}))),
    Text("")));
  const auto shown = [&window] {
    window.host.now += kLong;
    return !Filled(window.Paint(kWidth, kHeight), kFill).empty();
  };
  const auto click = [&window](float x, float y) {
    Send(window, PointerAction::kMove, x, y);
    Press(window, x, y);
    Release(window, x, y);
    window.Paint(kWidth, kHeight);
  };
  CHECK(shown());
  click(8, 10);  // Also where the pointer would bring it out.
  CHECK_FALSE(pinned.get());
  CHECK_FALSE(shown());
  Send(window, PointerAction::kMove, 9, 12);
  CHECK_FALSE(shown());
  Send(window, PointerAction::kMove, 200, 12);
  Send(window, PointerAction::kMove, 5, 12);
  window.Paint(kWidth, kHeight);
  CHECK(shown());
  click(20, 20);
  CHECK(pinned.get());
  Send(window, PointerAction::kMove, 300, 200);
  window.Paint(kWidth, kHeight);
  CHECK(shown());
}

TEST_CASE("what is under it does not get the pointer, unless it is hidden") {
  Log log;
  PanelWindow panel(PanelSide::kLeft, false, Box({.width = kSize}, Text("")),
                    Element(std::make_unique<Control>(&log, "content")));
  Press(panel.window, 50, 150);
  Release(panel.window, 50, 150);
  CHECK(std::ranges::contains(log, "content press"));
  panel.Move(2, 150);
  CHECK(panel.Shown());
  log.clear();
  Press(panel.window, 50, 150);
  Release(panel.window, 50, 150);
  Press(panel.window, 2, 150);  // In the gap beside it.
  Release(panel.window, 2, 150);
  CHECK_FALSE(std::ranges::contains(log, "content press"));
}

TEST_CASE("a drag to the edge does not bring it out") {
  Log log;
  PanelWindow panel(PanelSide::kLeft, false, Box({.width = kSize}, Text("")),
                    Element(std::make_unique<Control>(&log, "content")));
  Press(panel.window, 200, 150);
  panel.Move(2, 150);
  CHECK_FALSE(panel.Shown());
  Release(panel.window, 2, 150);
  CHECK(panel.Shown());
}

TEST_CASE("the keyboard brings it out, and Escape hides it") {
  Log log;
  PanelWindow panel(
    PanelSide::kLeft, false,
    Box({.width = kSize}, Column({}, Button({.label = "a"}), Button({.label = "b"}))),
    Button({.label = "content"}));
  Down(panel.window, Key::kTab);
  CHECK(panel.Shown());
  Down(panel.window, Key::kTab);
  CHECK(panel.Shown());
  SUBCASE("Escape") {
    Down(panel.window, Key::kEscape);
    CHECK_FALSE(panel.Shown());
    CHECK_FALSE(panel.Shown());  // The focus does not come back.
  }
  SUBCASE("the focus goes on") {
    Down(panel.window, Key::kTab);
    CHECK_FALSE(panel.Shown());
  }
}

TEST_CASE("it stays while the user types in it, but not for a button that was clicked") {
  const Signal<std::string> text{std::string()};
  const FocusHandle field;
  PanelWindow panel(PanelSide::kLeft, false,
                    Box({.width = kSize}, Column({}, TextField({.value = text, .focus = field}),
                                                 Button({.label = "a"}))),
                    Text(""));
  SUBCASE("the app gives the focus") {
    field.Focus();
    CHECK(panel.Shown());
    CHECK(panel.window.host.text_input != nullptr);
    panel.pinned.set(true);
    CHECK(panel.window.host.text_input != nullptr);
    panel.pinned.set(false);
    CHECK_FALSE(panel.Shown());
    CHECK(panel.window.host.text_input == nullptr);
  }
  SUBCASE("a click on the field") {
    panel.Move(2, 150);
    panel.AtRest();
    Press(panel.window, 50, 20);
    Release(panel.window, 50, 20);
    panel.Move(300, 150);
    CHECK(panel.Shown());
    Press(panel.window, 300, 150);
    Release(panel.window, 300, 150);
    CHECK_FALSE(panel.Shown());
  }
  SUBCASE("a click on the button") {
    panel.Move(2, 150);
    panel.AtRest();
    Press(panel.window, 30, 50);
    Release(panel.window, 30, 50);
    panel.Move(300, 150);
    CHECK_FALSE(panel.Shown());
  }
}

TEST_CASE("it stays for what takes keys without an input method") {
  const Signal<std::string> text{std::string()};
  const Signal<std::optional<Shortcut>> keys{std::nullopt};
  bool digits = false;
  SUBCASE("digits") { digits = true; }
  SUBCASE("a shortcut that is recorded") {}
  PanelWindow panel(
    PanelSide::kLeft, false,
    Box({.width = kSize}, Column({}, digits ? TextField({.value = text, .digits_only = true})
                                            : ShortcutField({.value = keys}))),
    Text(""));
  panel.Move(2, 150);
  panel.AtRest();
  Press(panel.window, 50, 20);
  Release(panel.window, 50, 20);
  panel.Move(300, 150);
  CHECK(panel.Shown());
  panel.window.root.OnKey({.text = "2", .symbol = "2"});
  if (digits) {
    CHECK(text.get() == "2");
  }
}

TEST_CASE("hiding it during a press in its field does not bring it back") {
  const Signal<std::string> text{"word"};
  PanelWindow panel(PanelSide::kLeft, true,
                    Box({.width = kSize}, Column({}, TextField({.value = text}))), Text(""));
  Press(panel.window, 50, 20);
  panel.pinned.set(false);
  CHECK_FALSE(panel.Shown());
}

TEST_CASE("it stays while a menu of it is open") {
  PanelWindow panel(
    PanelSide::kLeft, false,
    Box({.width = kSize},
        Column({}, MenuButton({.label = "m",
                               .items = [] { return std::vector<MenuItem>{{.label = "one"}}; }}))),
    Text(""));
  panel.Move(2, 150);
  CHECK(panel.Shown());
  Press(panel.window, 20, 20);
  Release(panel.window, 20, 20);
  REQUIRE(panel.window.host.popups.size() == 1);
  CHECK(panel.Shown());
  CHECK(panel.window.host.popups_closed == 0);
  // The pointer went on the menu, beside the panel.
  panel.window.root.TrackPointer({.x = 300, .y = 150});
  panel.window.root.OnPopupClosed();
  CHECK_FALSE(panel.Shown());
}

TEST_CASE("the app hides it under the pointer, with the focus in it") {
  const Signal<std::string> text{std::string()};
  const Signal<bool> pinned{false};
  const SidePanelHandle handle;
  TestWindow window(
    SidePanel({.pinned = pinned, .fill = kFill, .handle = handle},
              Box({.width = kSize},
                  Column({}, TextField({.value = text, .on_submit = [handle] { handle.Hide(); }}))),
              Box({.fill = kGreen}, Text(""))));
  window.root.OnFocusChange(true);
  const auto shown = [&window] {
    for (int i = 0; i < 3; ++i) {
      window.Paint(kWidth, kHeight);
      window.host.now += kLong;
    }
    return !Filled(window.Paint(kWidth, kHeight), kFill).empty();
  };
  handle.Hide();  // Nothing to hide: it still comes out.
  Send(window, PointerAction::kMove, 2, 150);
  CHECK(shown());
  ClickAt(window, 40, 25);
  REQUIRE(Carets(window.Paint(kWidth, kHeight)).size() == 1);
  Down(window, Key::kEnter);
  CHECK_FALSE(shown());
  CHECK(Carets(window.Paint(kWidth, kHeight)).empty());
  // The pointer is where the panel was, but not at the edge.
  Send(window, PointerAction::kMove, 42, 26);
  CHECK_FALSE(shown());
  Send(window, PointerAction::kMove, 2, 150);
  CHECK(shown());
  // Docked it stays.
  pinned.set(true);
  handle.Hide();
  CHECK(shown());
}

TEST_CASE("a dialog that belongs to the panel keeps its focus") {
  const Signal<bool> open{false};
  const Signal<std::string> text{std::string()};
  PanelWindow panel(
    PanelSide::kLeft, false,
    Box({.width = kSize},
        Column({}, Button({.label = "a", .on_click = [open] { open.set(true); }}),
               Dialog({.open = open}, [text] { return TextField({.value = text}); }))),
    Text(""));
  panel.Move(2, 150);
  panel.AtRest();
  Press(panel.window, 30, 20);
  Release(panel.window, 30, 20);
  REQUIRE(open.get());
  CHECK(panel.Shown());
  CHECK(panel.window.host.text_input != nullptr);
  SUBCASE("it closes, and the panel hides") {
    panel.Move(300, 150);
    open.set(false);
    CHECK_FALSE(panel.Shown());
  }
  SUBCASE("the panel is docked and hidden meanwhile") {
    panel.pinned.set(true);
    panel.pinned.set(false);
    CHECK_FALSE(panel.Shown());
    CHECK(panel.window.host.text_input != nullptr);
    open.set(false);
    CHECK_FALSE(panel.Shown());
  }
}

TEST_CASE("closing a dialog does not bring back a panel that was hidden meanwhile") {
  const Signal<bool> open{false};
  const Signal<std::string> text{std::string()};
  const FocusHandle field;
  PanelWindow panel(PanelSide::kLeft, true,
                    Box({.width = kSize}, Column({}, TextField({.value = text, .focus = field}))),
                    Column({}, Dialog({.open = open}, [] { return Button({.label = "ok"}); })));
  field.Focus();
  panel.AtRest();
  REQUIRE(panel.window.host.text_input != nullptr);
  open.set(true);
  panel.AtRest();
  panel.pinned.set(false);
  CHECK_FALSE(panel.Shown());
  open.set(false);
  CHECK_FALSE(panel.Shown());
  CHECK(panel.window.host.text_input == nullptr);
}

TEST_CASE("a dialog beside the panel gives the focus back to a field in it") {
  const Signal<bool> open{false};
  const Signal<std::string> text{std::string()};
  const FocusHandle field;
  PanelWindow panel(PanelSide::kLeft, false,
                    Box({.width = kSize}, Column({}, TextField({.value = text, .focus = field}))),
                    Column({}, Dialog({.open = open}, [] { return Button({.label = "ok"}); })));
  field.Focus();
  CHECK(panel.Shown());
  open.set(true);
  CHECK(panel.Shown());
  CHECK(panel.window.host.text_input == nullptr);
  open.set(false);
  CHECK(panel.Shown());
  CHECK(panel.window.host.text_input != nullptr);
}

TEST_CASE("a menu that assistive technology opens in a hidden panel brings that out") {
  PanelWindow panel(
    PanelSide::kLeft, false,
    Box({.width = kSize},
        Column({}, MenuButton({.label = "m",
                               .items = [] { return std::vector<MenuItem>{{.label = "one"}}; }}))),
    Text(""));
  for (const AccessibleNode& node : panel.window.root.GetAccessibleTree().nodes) {
    if (node.name == "m") {
      CHECK(panel.window.root.Perform(node.id, {.kind = AccessibleAction::Kind::kClick}));
      break;
    }
  }
  REQUIRE(panel.window.host.popups.size() == 1);
  CHECK(panel.Shown());
  CHECK(panel.window.host.popups_closed == 0);
  panel.window.root.OnPopupClosed();
  CHECK_FALSE(panel.Shown());
}

TEST_CASE("a clicked button that was disabled during a dialog does not hold the panel open") {
  const Signal<bool> open{false};
  const Signal<bool> busy{false};
  PanelWindow panel(PanelSide::kLeft, false,
                    Box({.width = kSize}, Column({},
                                                 Button({.label = "a",
                                                         .on_click =
                                                           [open, busy] {
                                                             busy.set(true);
                                                             open.set(true);
                                                           },
                                                         .disabled = busy}),
                                                 Dialog({.open = open}, [] { return Text("x"); }))),
                    Text(""));
  panel.Move(2, 150);
  panel.AtRest();
  Press(panel.window, 30, 20);
  Release(panel.window, 30, 20);
  REQUIRE(open.get());
  CHECK(panel.Shown());
  panel.Move(300, 150);
  open.set(false);
  busy.set(false);
  CHECK_FALSE(panel.Shown());
}

TEST_CASE("the focus is never in a panel that is out of sight") {
  const Signal<bool> open{false};
  const Signal<bool> pinned{false};
  TestWindow window(Column(
    {}, Button({.label = "open", .on_click = [open] { open.set(true); }}),
    Dialog({.open = open}, [pinned] {
      return Box({.width = 300, .height = 200},
                 SidePanel({.pinned = pinned, .fill = kFill},
                           Box({.width = kSize}, Column({}, Button({.label = "a"}))), Text("")));
    })));
  window.root.OnFocusChange(true);
  window.Paint(kWidth, kHeight);
  Press(window, 20, 10);
  Release(window, 20, 10);
  REQUIRE(open.get());
  window.Paint(kWidth, kHeight);  // Focuses the first button, though the pointer opened the dialog.
  window.host.now += kLong;
  CHECK_FALSE(Filled(window.Paint(kWidth, kHeight), kFill).empty());
}

TEST_CASE("in a corner of two panels only the outer one comes out") {
  const Signal<bool> pinned{false};
  TestWindow window(SidePanel({.pinned = pinned, .fill = kFill}, Box({.width = kSize}, Text("")),
                              SidePanel({.pinned = pinned, .side = PanelSide::kTop, .fill = kRed},
                                        Box({.height = kSize}, Text("")), Text(""))));
  window.Paint(kWidth, kHeight);
  Send(window, PointerAction::kMove, 2, 2);
  window.Paint(kWidth, kHeight);
  window.host.now += std::chrono::milliseconds(100);
  const Frame frame = window.Paint(kWidth, kHeight);
  CHECK_FALSE(Filled(frame, kFill).empty());
  CHECK(Filled(frame, kRed).empty());
}

TEST_CASE("panels at two sides") {
  const Signal<bool> left{true};
  const Signal<bool> right{false};
  TestWindow window(
    SidePanel({.pinned = left, .fill = kFill}, Box({.width = kSize}, Text("")),
              SidePanel({.pinned = right, .side = PanelSide::kRight, .fill = kRed},
                        Box({.width = kSize}, Text("")), Box({.fill = kGreen}, Text("")))));
  window.Paint(kWidth, kHeight);
  Send(window, PointerAction::kMove, kWidth - 2, 150);
  window.Paint(kWidth, kHeight);
  window.host.now += kLong;
  Frame frame = window.Paint(kWidth, kHeight);
  CHECK(Filled(frame, kRed).at(0).x == kWidth - kSize - kMargin);
  CHECK(Filled(frame, kGreen).at(0).width == kWidth - kSize - kLine);
  right.set(true);
  frame = window.Paint(kWidth, kHeight);
  CHECK(Filled(frame, kGreen).at(0).width == kWidth - (2 * (kSize + kLine)));
}

TEST_CASE("assistive technology reads a hidden panel as not visible") {
  PanelWindow panel(PanelSide::kLeft, false, Text("in it"), Text(""));
  const auto visible = [&panel] {
    for (const AccessibleNode& node : panel.window.root.GetAccessibleTree().nodes) {
      if (node.name == "in it") {
        return node.states.visible;
      }
    }
    FAIL("no node");
    return false;
  };
  panel.AtRest();
  CHECK_FALSE(visible());
  panel.pinned.set(true);
  panel.AtRest();
  CHECK(visible());
}

}  // namespace
}  // namespace mimikit
