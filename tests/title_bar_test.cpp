#include "ui/title_bar.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <doctest/doctest.h>

#include "core/accessibility.hpp"
#include "core/text_input.hpp"
#include "core/window_frame.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/style.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

constexpr float kWidth = 300;
constexpr float kHeight = 200;
constexpr float kBar = style::kTitleBarHeight;
// The middles of the buttons of a window that is kWidth wide.
constexpr float kButtonY = 18;
constexpr float kClose = 282;
constexpr float kMaximize = 250;
constexpr float kMinimize = 218;

// A window that the window system leaves to the app to frame.
WindowFrameState Framed() {
  return {.title_bar = true,
          .active = true,
          .resizable = {.top = true, .bottom = true, .left = true, .right = true}};
}

Frame Paint(TestWindow& window) { return window.Paint(kWidth, kHeight); }

// Shows `window` with a title bar, with the focus.
void Show(TestWindow& window, const WindowFrameState& frame = Framed()) {
  window.root.set_frame(frame);
  window.root.set_title("Title");
  window.root.OnFocusChange(true);
  Paint(window);
}

void Move(TestWindow& window, float x, float y) { Send(window, PointerAction::kMove, x, y); }

void Click(TestWindow& window, float x, float y) {
  Move(window, x, y);
  Press(window, x, y);
  Release(window, x, y);
}

void DoubleClick(TestWindow& window, float x, float y) {
  Click(window, x, y);
  window.root.OnPointer({.action = PointerAction::kPress,
                         .position = {.x = x, .y = y},
                         .button = PointerButton::kPrimary,
                         .clicks = 2});
}

CursorShape Cursor(const TestWindow& window) {
  return window.host.cursors.empty() ? CursorShape::kDefault : window.host.cursors.back();
}

// The buttons of the bar in what assistive technology reads, by their names.
std::optional<AccessibleNode> Node(const TestWindow& window, const std::string& name) {
  for (const AccessibleNode& node : window.root.GetAccessibleTree().nodes) {
    if (node.name == name) {
      return node;
    }
  }
  return std::nullopt;
}

bool Perform(TestWindow& window, const std::string& name) {
  const std::optional<AccessibleNode> node = Node(window, name);
  REQUIRE(node.has_value());
  return window.root.Perform(node->id, {.kind = AccessibleAction::Kind::kClick});
}

TEST_CASE("the content lies below a title bar, and fills the window without one") {
  Probed content;
  Probe* const probe = content.probe;
  TestWindow window(std::move(content.element));
  Paint(window);
  CHECK(probe->bounds() == Rect{0, 0, kWidth, kHeight});

  // The Paint that follows is not asked for.
  window.root.set_frame(Framed());
  CHECK(window.host.invalidations == 0);
  Paint(window);
  CHECK(probe->bounds() == Rect{0, kBar, kWidth, kHeight - kBar});
  CHECK(window.root.window_size() == Size{kWidth, kHeight});

  window.root.set_frame({.fullscreen = true});
  CHECK(window.host.invalidations == 0);
  Paint(window);
  CHECK(probe->bounds() == Rect{0, 0, kWidth, kHeight});
}

TEST_CASE("only what changes what a title bar shows asks for a frame") {
  TestWindow window(Text("content"));
  Paint(window);
  window.root.set_title("one");
  window.root.set_title_bar_labels({.close = "Đóng"});
  CHECK(window.host.invalidations == 0);

  Show(window);
  const int before = window.host.invalidations;
  window.root.set_title("Title");
  CHECK(window.host.invalidations == before);

  const int told = window.host.accessible_changes;
  window.root.set_title_bar_labels({.close = "Fermer"});
  CHECK(window.host.invalidations == before);
  CHECK(window.host.accessible_changes > told);
  CHECK(Node(window, "Fermer").has_value());

  window.root.set_title("two");
  CHECK(window.host.invalidations == before + 1);
}

TEST_CASE("a new state of the window asks for no frame, as a paint follows") {
  TestWindow window(Text("content"));
  Show(window);
  const int before = window.host.invalidations;
  WindowFrameState frame = Framed();
  frame.active = false;
  frame.can_minimize = false;
  window.root.set_frame(frame);
  window.root.set_title("two");
  CHECK(window.host.invalidations == before);
  Paint(window);
  window.root.set_title("three");
  CHECK(window.host.invalidations == before + 1);
}

TEST_CASE("the title is in the middle, moves aside for the buttons and is cut") {
  TestWindow window(Column({}));
  window.root.set_frame(Framed());
  window.root.set_title("Title");
  const float width =
    TextLayout::Create(window.shaper, "Title", {.font = {.weight = 600}, .size = style::kTextSize})
      ->size()
      .width;
  const auto left = [&window](float wide) {
    return Runs(window.Paint(wide, kHeight)).at(0).origin.x;
  };
  CHECK(left(400) == doctest::Approx((400 - width) / 2));
  // The buttons and the space beside the title leave just enough.
  constexpr float kButtons = 3 * (style::kTitleButtonSize + style::kTitleButtonGap);
  const float narrow = width + kButtons + (2 * style::kTitlePaddingX) + 2;
  CHECK(left(narrow) < (narrow - width) / 2);
  CHECK(left(narrow) >= style::kTitlePaddingX);

  const size_t all = Runs(window.Paint(400, kHeight)).at(0).glyphs.size();
  const std::vector<GlyphRun> cut = Runs(window.Paint(narrow - 20, kHeight));
  REQUIRE_FALSE(cut.empty());
  CHECK(cut.at(0).glyphs.size() < all);
  CHECK(Runs(window.Paint(kButtons, kHeight)).empty());
}

TEST_CASE("the title of a window that is not in use has the secondary color") {
  TestWindow window(Column({}));
  Show(window);
  CHECK(Runs(Paint(window)).at(0).color == kLightTheme.text);
  WindowFrameState frame = Framed();
  frame.active = false;
  window.root.set_frame(frame);
  CHECK(Runs(Paint(window)).at(0).color == kLightTheme.secondary_text);
}

TEST_CASE("a border is drawn along the edges that can resize the window") {
  TestWindow window(Column({}));
  const auto edges = [&window](const WindowFrameState& frame) {
    window.root.set_frame(frame);
    std::vector<Rect> rects = Filled(Paint(window), kLightTheme.border);
    // The line below the bar.
    std::erase(rects, Rect{0, kBar - 1, kWidth, 1});
    return rects;
  };
  CHECK(edges(Framed()) == std::vector<Rect>{{0, 0, kWidth, 1},
                                             {0, kHeight - 1, kWidth, 1},
                                             {0, 0, 1, kHeight},
                                             {kWidth - 1, 0, 1, kHeight}});
  WindowFrameState tiled = Framed();
  tiled.resizable = {.right = true};
  CHECK(edges(tiled) == std::vector<Rect>{{kWidth - 1, 0, 1, kHeight}});
  WindowFrameState maximized = Framed();
  maximized.maximized = true;
  CHECK(edges(maximized).empty());
}

TEST_CASE("the buttons of the title bar do what they say") {
  TestWindow window(Column({}));
  Show(window);
  Click(window, kMinimize, kButtonY);
  CHECK(window.host.minimizes == 1);
  Click(window, kMaximize, kButtonY);
  CHECK(window.host.maximize_toggles == 1);
  Click(window, kClose, kButtonY);
  CHECK(window.host.closes == 1);
  CHECK(window.host.moves_started == 0);
  CHECK(Cursor(window) == CursorShape::kDefault);
}

TEST_CASE("a button of the title bar has a fill under the pointer and when pressed") {
  TestWindow window(Column({}));
  Show(window);
  const Rect close{268, 4, style::kTitleButtonSize, style::kTitleButtonSize};
  Move(window, kClose, kButtonY);
  CHECK(Filled(Paint(window), kLightTheme.button_hovered) == std::vector{close});
  Press(window, kClose, kButtonY);
  CHECK(Filled(Paint(window), kLightTheme.button_pressed) == std::vector{close});
  Move(window, kClose, 100);
  Release(window, kClose, 100);
  CHECK(window.host.closes == 0);
}

TEST_CASE("a title bar has only the buttons that can do something") {
  TestWindow window(Column({}));
  WindowFrameState frame = Framed();
  frame.can_minimize = false;
  frame.can_maximize = false;
  Show(window, frame);
  CHECK_FALSE(Node(window, "Minimize").has_value());
  CHECK_FALSE(Node(window, "Maximize").has_value());
  CHECK(Node(window, "Close").has_value());
  Click(window, kMaximize, kButtonY);
  Click(window, kMinimize, kButtonY);
  CHECK(window.host.maximize_toggles == 0);
  CHECK(window.host.minimizes == 0);

  // Without maximizing, minimizing is beside closing.
  frame.can_minimize = true;
  window.root.set_frame(frame);
  Paint(window);
  Click(window, kMaximize, kButtonY);
  CHECK(window.host.minimizes == 1);
}

TEST_CASE("the title bar never takes the focus from the content") {
  Log log;
  const Signal<std::string> value{std::string()};
  TestWindow window(
    Column({}, Element(std::make_unique<Control>(&log, "a")), TextField({.value = value})));
  Show(window);
  Down(window, Key::kTab);
  Down(window, Key::kTab);
  Paint(window);
  const TextInputClient* const field = window.host.text_input;
  REQUIRE(field != nullptr);
  log.clear();
  for (const float x : {20.0F, kMinimize, kMaximize, kClose}) {
    Click(window, x, kButtonY);
    Send(window, PointerAction::kPress, x, kButtonY, PointerButton::kSecondary);
    Send(window, PointerAction::kPress, x, kButtonY, PointerButton::kMiddle);
  }
  CHECK(window.host.text_input == field);
  CHECK(log.empty());
  // Tab stays in the content.
  Down(window, Key::kTab);
  CHECK(log == Log{"a ring"});
}

TEST_CASE("a press on the title bar or an edge ends a composition, so that closing loses nothing") {
  const Signal<std::string> value(std::string{});
  TestWindow window(TextField({.value = value}));
  Show(window);
  Press(window, 100, kBar + 10);
  Release(window, 100, kBar + 10);
  REQUIRE(window.host.text_input != nullptr);
  window.root.OnTextInput({.preedit = "chào"});
  CHECK(value.Peek().empty());
  window.host.changes.clear();

  SUBCASE("the bar") { Press(window, 50, kButtonY); }
  SUBCASE("a button") {
    Press(window, kClose, kButtonY);
    Release(window, kClose, kButtonY);
    CHECK(window.host.closes == 1);
  }
  SUBCASE("an edge") { Press(window, 2, 100); }
  CHECK(value.Peek() == "chào");
  // Which has the input method start anew.
  CHECK(window.host.changes == std::vector{TextChangeCause::kOther});
  CHECK(window.host.text_input != nullptr);
}

TEST_CASE("a drag of the title bar moves the window once it has gone far enough") {
  TestWindow window(Column({}));
  Show(window);
  Move(window, 50, kButtonY);
  Press(window, 50, kButtonY);
  Move(window, 50 + style::kDragThreshold - 1, kButtonY);
  CHECK(window.host.moves_started == 0);
  Move(window, 50 + style::kDragThreshold, kButtonY);
  CHECK(window.host.moves_started == 1);
  // The press is over, also without a release.
  Move(window, 100, kButtonY);
  CHECK(window.host.moves_started == 1);

  Click(window, 50, kButtonY);
  Move(window, 100, kButtonY);
  CHECK(window.host.moves_started == 1);
}

TEST_CASE("a double click on the title bar maximizes the window, if that can be done") {
  TestWindow window(Column({}));
  Show(window);
  DoubleClick(window, 50, kButtonY);
  CHECK(window.host.maximize_toggles == 1);
  Move(window, 90, kButtonY);
  CHECK(window.host.moves_started == 0);
  Release(window, 90, kButtonY);

  WindowFrameState frame = Framed();
  frame.can_maximize = false;
  window.root.set_frame(frame);
  Paint(window);
  DoubleClick(window, 50, kButtonY);
  CHECK(window.host.maximize_toggles == 1);
  Move(window, 90, kButtonY);
  CHECK(window.host.moves_started == 1);
}

TEST_CASE("the secondary button on the title bar opens the window menu") {
  TestWindow window(Column({}));
  Show(window);
  Move(window, 50, kButtonY);
  Press(window, 50, kButtonY);
  Send(window, PointerAction::kPress, 50, kButtonY, PointerButton::kSecondary);
  CHECK(window.host.window_menus == std::vector{Point{50, kButtonY}});
  Move(window, 90, kButtonY);
  CHECK(window.host.moves_started == 0);

  WindowFrameState frame = Framed();
  frame.has_menu = false;
  window.root.set_frame(frame);
  Send(window, PointerAction::kPress, 50, kButtonY, PointerButton::kSecondary);
  CHECK(window.host.window_menus.size() == 1);
}

TEST_CASE("a press near a resizable edge resizes the window") {
  TestWindow window(Column({}));
  Show(window);
  using E = WindowEdge;
  using C = CursorShape;
  struct Case {
    Point at{};
    E edge{};
    C cursor{};
  };
  const Case cases[] = {
    {{150, 4}, E::kTop, C::kResizeVertical},
    {{150, kHeight - 5}, E::kBottom, C::kResizeVertical},
    {{4, 100}, E::kLeft, C::kResizeHorizontal},
    {{kWidth - 5, 100}, E::kRight, C::kResizeHorizontal},
    {{1, 1}, E::kTopLeft, C::kResizeDiagonalDown},
    {{15, 4}, E::kTopLeft, C::kResizeDiagonalDown},
    {{4, 15}, E::kTopLeft, C::kResizeDiagonalDown},
    {{kWidth - 16, 2}, E::kTopRight, C::kResizeDiagonalUp},
    {{kWidth - 2, 15}, E::kTopRight, C::kResizeDiagonalUp},
    {{2, kHeight - 16}, E::kBottomLeft, C::kResizeDiagonalUp},
    {{15, kHeight - 2}, E::kBottomLeft, C::kResizeDiagonalUp},
    {{kWidth - 2, kHeight - 2}, E::kBottomRight, C::kResizeDiagonalDown},
    {{16, 2}, E::kTop, C::kResizeVertical},
    {{2, 16}, E::kLeft, C::kResizeHorizontal},
  };
  for (const Case& c : cases) {
    CAPTURE(c.at.x);
    CAPTURE(c.at.y);
    window.host.resizes.clear();
    Move(window, c.at.x, c.at.y);
    CHECK(Cursor(window) == c.cursor);
    Press(window, c.at.x, c.at.y);
    CHECK(window.host.resizes == std::vector{c.edge});
    Release(window, c.at.x, c.at.y);
  }
  Move(window, 5, 100);
  CHECK(Cursor(window) == C::kDefault);
}

TEST_CASE("nothing under an edge that resizes is hovered, pressed or focused") {
  Log log;
  auto made = std::make_unique<Control>(&log, "a");
  made->shape = CursorShape::kText;
  TestWindow window(Column({}, Element(std::move(made))));
  Show(window);
  Down(window, Key::kTab);
  log.clear();
  for (const PointerButton button :
       {PointerButton::kPrimary, PointerButton::kSecondary, PointerButton::kMiddle}) {
    Move(window, 2, kBar + 10);
    Send(window, PointerAction::kPress, 2, kBar + 10, button);
    Send(window, PointerAction::kRelease, 2, kBar + 10, button);
  }
  CHECK(window.host.resizes == std::vector{WindowEdge::kLeft});
  // The release finds no press, and nothing else comes.
  CHECK(log.empty());
  // The close button reaches the corner.
  Move(window, kWidth - 4, kButtonY - 4);
  Press(window, kWidth - 4, kButtonY - 4);
  CHECK(window.host.resizes.back() == WindowEdge::kTopRight);
  CHECK(Filled(Paint(window), kLightTheme.button_pressed).empty());
}

TEST_CASE("edges that are tiled or of a maximized window do not resize") {
  TestWindow window(Column({}));
  WindowFrameState frame = Framed();
  frame.resizable = {.bottom = true, .right = true};
  Show(window, frame);
  Press(window, 2, 100);
  Release(window, 2, 100);
  Press(window, 150, 2);
  Release(window, 150, 2);
  CHECK(window.host.resizes.empty());
  // Only one edge of this corner can be dragged.
  Press(window, 2, kHeight - 2);
  Release(window, 2, kHeight - 2);
  CHECK(window.host.resizes == std::vector{WindowEdge::kBottom});

  frame = Framed();
  frame.maximized = true;
  window.root.set_frame(frame);
  Paint(window);
  Press(window, 2, 100);
  CHECK(window.host.resizes.size() == 1);
}

TEST_CASE("the edges do not resize during a press or while a popup is open") {
  Log log;
  TestWindow window(Column({.align = Align::kStart}, Element(std::make_unique<Control>(&log, "a")),
                           MenuButton({.label = "File", .items = [] {
                                         return std::vector<MenuItem>{{.label = "New"}};
                                       }})));
  Show(window);
  Move(window, 20, kBar + 10);
  Press(window, 20, kBar + 10);
  Move(window, 2, kBar + 10);
  CHECK(Cursor(window) == CursorShape::kDefault);
  Release(window, 2, kBar + 10);
  CHECK(Cursor(window) == CursorShape::kResizeHorizontal);

  Click(window, 20, kBar + 30);
  REQUIRE(window.host.popups.size() == 1);
  Move(window, 2, 100);
  CHECK(Cursor(window) == CursorShape::kDefault);
  Press(window, 2, 100);
  CHECK(window.host.resizes.empty());
}

TEST_CASE("the wheel scrolls at an edge that resizes") {
  Probed content(100, 1000);
  Probe* const probe = content.probe;
  TestWindow window(Scroll(std::move(content.element)));
  Show(window);
  window.root.OnScroll({.position = {.x = 2, .y = 100}, .delta = {.y = 30}});
  Paint(window);
  CHECK(probe->ToWindow({}).y == -30);
}

TEST_CASE("the title bar works while a dialog is open, which lies below it") {
  Probed inside(100, 500);
  Probe* const probe = inside.probe;
  std::optional<Element> element(std::move(inside.element));
  TestWindow window(
    Dialog({.open = Signal(true), .padding = 0}, [&element] { return std::move(*element); }));
  Show(window);
  Paint(window);
  CHECK(probe->bounds().y == kBar + style::kDialogMargin);
  CHECK(probe->bounds().height == kHeight - kBar - (2 * style::kDialogMargin));
  Click(window, kClose, kButtonY);
  CHECK(window.host.closes == 1);
  Move(window, 50, kButtonY);
  Press(window, 50, kButtonY);
  Move(window, 90, kButtonY);
  CHECK(window.host.moves_started == 1);
  CHECK(Perform(window, "Minimize"));
  CHECK(window.host.minimizes == 1);
}

TEST_CASE("a popup stays by what is seen below the title bar") {
  std::unique_ptr<Widget> made =
    Scroll(Column({.align = Align::kStart},
                  MenuButton({.label = "File",
                              .items = [] { return std::vector<MenuItem>{{.label = "New"}}; }}),
                  Probed(10, 1000).element))
      .Take();
  Widget* const scroll = made.get();
  TestWindow window{Element(std::move(made))};
  Show(window);
  Click(window, 20, kBar + 10);
  REQUIRE(window.host.popups.size() == 1);
  CHECK(window.host.popups[0].anchor.y == kBar);

  scroll->OnScroll({.y = 10});
  Paint(window);
  REQUIRE_FALSE(window.host.moves.empty());
  CHECK(window.host.moves.back().y == kBar);
  CHECK(window.host.moves.back().height == window.host.popups[0].anchor.height - 10);
  // Nothing in the bar is hovered meanwhile.
  Move(window, kClose, kButtonY);
  CHECK(Filled(Paint(window), kLightTheme.button_hovered).empty());
  CHECK_FALSE(Perform(window, "Close"));
}

TEST_CASE("a drag scrolls past the end of the window, not of what is below the title bar") {
  std::string text = "00";
  for (int i = 1; i < 30; ++i) {
    text += '\n' + std::to_string(i);
  }
  std::unique_ptr<Widget> made = Scroll(Text(std::move(text), {.selectable = true})).Take();
  Widget* const view = made.get();
  TestWindow window{Element(std::move(made))};
  Show(window);
  const auto run = [&window] {
    for (int i = 0; i < 5; ++i) {
      window.host.now += std::chrono::milliseconds(50);
      Paint(window);
    }
  };
  Move(window, 10, 60);
  Press(window, 10, 60);
  // Further down than the content is high.
  Move(window, 20, kHeight - 20);
  run();
  CHECK(view->scroll_offset().y == 0);
  // The last pixel of the window counts as past it, where the pointer cannot leave a screen.
  Move(window, 20, kHeight - 0.5F);
  run();
  CHECK(view->scroll_offset().y > 0);
}

TEST_CASE("assistive technology reads and clicks the buttons of the title bar") {
  TestWindow window(Button({.label = "content"}));
  Show(window);
  const AccessibleTree tree = window.root.GetAccessibleTree();
  CHECK(tree.nodes[0].bounds == Rect{0, 0, kWidth, kHeight});
  std::vector<std::string> names;
  for (size_t i = 1; i < tree.nodes.size(); ++i) {
    CHECK(tree.nodes[i].role == Role::kButton);
    CHECK(tree.nodes[i].parent == 0);
    CHECK(tree.nodes[i].states.visible);
    CHECK(tree.nodes[i].states.focusable == (i == 4));
    names.push_back(tree.nodes[i].name);
  }
  CHECK(names == std::vector<std::string>{"Minimize", "Maximize", "Close", "content"});
  CHECK(Perform(window, "Maximize"));
  CHECK(window.host.maximize_toggles == 1);
  CHECK(Perform(window, "Close"));
  CHECK(window.host.closes == 1);

  WindowFrameState frame = Framed();
  frame.maximized = true;
  window.root.set_frame(frame);
  Paint(window);
  CHECK(Node(window, "Restore").has_value());
  CHECK_FALSE(Node(window, "Maximize").has_value());
}

TEST_CASE("the tooltip of a button of the title bar names it") {
  TestWindow window(Column({}));
  Show(window);
  const size_t title = Runs(Paint(window)).size();
  Move(window, kClose, kButtonY);
  window.host.now += std::chrono::seconds(1);
  CHECK(Runs(Paint(window)).size() == title + 1);
}

TEST_CASE("a title bar can go while the pointer is on it or pressed one of its buttons") {
  TestWindow window(Column({}));
  Show(window);
  Move(window, kClose, kButtonY);
  window.host.now += std::chrono::seconds(1);
  Press(window, kClose, kButtonY);
  window.root.set_frame({.fullscreen = true});
  Release(window, kClose, kButtonY);
  CHECK(window.host.closes == 0);
  CHECK(Runs(Paint(window)).empty());

  // The same for one button.
  Show(window);
  Move(window, kMaximize, kButtonY);
  window.host.now += std::chrono::seconds(1);
  Paint(window);
  Press(window, kMaximize, kButtonY);
  WindowFrameState frame = Framed();
  frame.can_maximize = false;
  window.root.set_frame(frame);
  Release(window, kMaximize, kButtonY);
  CHECK(window.host.maximize_toggles == 0);
  Paint(window);
}

TEST_CASE("a click may take the title bar away at once") {
  TestWindow window(Column({}));
  window.host.on_maximize = [&window] { window.root.set_frame({.fullscreen = true}); };
  Show(window);
  Click(window, kMaximize, kButtonY);
  CHECK(window.host.maximize_toggles == 1);
  Paint(window);

  Show(window);
  CHECK(Perform(window, "Maximize"));
  Paint(window);

  Show(window);
  DoubleClick(window, 50, kButtonY);
  CHECK(window.host.maximize_toggles == 3);
  Release(window, 50, kButtonY);
  Paint(window);
}

}  // namespace
}  // namespace mimikit
