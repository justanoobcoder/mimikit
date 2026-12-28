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
#include "ui/theme.hpp"
#include "ui/widget.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// Shows in `popup` what `window` asked for last.
TestWindow& Show(TestWindow& window, std::optional<TestWindow>& popup) {
  REQUIRE_FALSE(window.host.popups.empty());
  popup.emplace(std::move(window.host.popups.back().content));
  popup->root.set_popup();
  popup->root.OnFocusChange(true);
  const Size size = window.host.popups.back().size;
  popup->Paint(size.width, size.height);
  return *popup;
}

// A window with a menu on a focusable widget of 200 by 20 at the top left.
struct Fixture {
  Fixture()
      : window(Column({}, If(shown, [this] {
                        return ContextMenu(Element(std::make_unique<Control>(&log, "child")),
                                           [this] {
                                             ++asked;
                                             return items;
                                           });
                      }))) {
    window.root.OnFocusChange(true);
    window.Paint(300, 200);
  }

  MenuItem Item(const std::string& label) {
    return {.label = label, .on_click = [this, label] { chosen.push_back(label); }};
  }

  void RightClick(float x = 10, float y = 10) {
    Send(window, PointerAction::kPress, x, y, PointerButton::kSecondary);
    Send(window, PointerAction::kRelease, x, y, PointerButton::kSecondary);
  }
  TestWindow& Open() {
    RightClick();
    return Show(window, popup);
  }
  Frame PaintPopup() {
    const Size size = window.host.popups.back().size;
    return popup->Paint(size.width, size.height);
  }
  int closed() const { return window.host.popups_closed; }

  Log log;
  std::vector<std::string> chosen;
  int asked = 0;
  std::vector<MenuItem> items{Item("one"), Item("two"), Item("three")};
  Signal<bool> shown{true};
  TestWindow window;
  std::optional<TestWindow> popup;
};

float RowHeight() { return TextSize("one").height + (2 * style::kOptionPadding); }

// The middle of the row at `index` of a menu without separators above it.
float RowMiddle(int index) {
  return style::kPopupPadding + ((static_cast<float>(index) + 0.5F) * RowHeight());
}

void Click(TestWindow& window, float y) {
  Send(window, PointerAction::kMove, 20, y);
  Press(window, 20, y);
  Release(window, 20, y);
}

// Where the marked row is, or an empty Rect.
Rect Marked(const Frame& frame) {
  for (const FrameItem& item : frame.items) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    if (rect != nullptr && rect->fill == kLightTheme.accent) {
      return rect->rect;
    }
  }
  return {};
}

TEST_CASE("a press of the secondary button opens a menu at the pointer") {
  Fixture f;
  Press(f.window, 10, 10);
  Release(f.window, 10, 10);
  CHECK(f.window.host.popups.empty());
  f.log.clear();
  Send(f.window, PointerAction::kPress, 30, 12, PointerButton::kSecondary);
  REQUIRE(f.window.host.popups.size() == 1);
  CHECK(f.window.host.popups[0].anchor == Rect{.x = 30, .y = 12, .width = 1, .height = 1});
  CHECK(f.window.host.popups[0].size.width == style::kMenuMinWidth);
  CHECK(f.asked == 1);
  // The child has the focus, as after any press.
  CHECK(f.log == Log{"child focus", "child press"});
  TestWindow& popup = Show(f.window, f.popup);
  CHECK(Marked(f.PaintPopup()).height == 0);  // Nothing is highlighted.
  // The release of the button chooses nothing.
  Send(popup, PointerAction::kRelease, 20, RowMiddle(0), PointerButton::kSecondary);
  CHECK(f.chosen.empty());
}

TEST_CASE("a choice runs once, after the menu has closed, also the same one again") {
  Fixture f;
  f.items[1].on_click = [&f] { f.chosen.push_back("after " + std::to_string(f.closed())); };
  for (int i = 0; i < 2; ++i) {
    TestWindow& popup = f.Open();
    Click(popup, RowMiddle(1));
    // Before the popup has gone.
    Click(popup, RowMiddle(0));
  }
  CHECK(f.chosen == std::vector<std::string>{"after 1", "after 2"});
  CHECK(f.asked == 2);
}

TEST_CASE("Escape, and the window system, close a menu without a choice") {
  Fixture f;
  TestWindow& popup = f.Open();
  Down(popup, Key::kDown);
  SUBCASE("Escape") {
    Down(popup, Key::kEscape);
    CHECK(f.closed() == 1);
  }
  SUBCASE("the window system") { f.window.root.OnPopupClosed(); }
  Down(popup, Key::kEnter);
  CHECK(f.chosen.empty());
}

TEST_CASE("the Menu key and Shift+F10 open the menu at the focused widget") {
  Fixture f;
  Down(f.window, Key::kMenu);
  CHECK(f.window.host.popups.empty());
  Down(f.window, Key::kTab);
  f.log.clear();
  SUBCASE("Menu") { Down(f.window, Key::kMenu); }
  SUBCASE("Shift+F10") { Down(f.window, Key::kF10, {.shift = true}); }
  REQUIRE(f.window.host.popups.size() == 1);
  CHECK(f.window.host.popups[0].anchor == Rect{.width = 300, .height = 20});
  CHECK(f.log.empty());
  TestWindow& popup = Show(f.window, f.popup);
  Down(popup, Key::kDown);
  Down(popup, Key::kEnter);
  CHECK(f.chosen == std::vector<std::string>{"one"});
}

TEST_CASE("a key that opens no menu goes on as before") {
  Fixture f;
  Down(f.window, Key::kTab);
  f.log.clear();
  Down(f.window, Key::kF10);
  Down(f.window, Key::kF10, {.shift = true, .control = true});
  f.items.clear();
  Down(f.window, Key::kMenu);
  CHECK(f.log == Log{"child key", "child key", "child key"});
  CHECK(f.window.host.popups.empty());
}

TEST_CASE("the innermost menu with items opens") {
  std::vector<MenuItem> inner{{.label = "inner"}};
  TestWindow window(ContextMenu(
    Column({.align = Align::kStart},
           ContextMenu(Probed(50, 20).element, [&inner] { return inner; }), Probed(50, 20).element),
    [] { return std::vector<MenuItem>{{.label = "outer"}, {.label = "outer"}}; }));
  window.root.OnFocusChange(true);
  window.Paint(300, 200);
  const auto height = [&window](float y) {
    Send(window, PointerAction::kPress, 10, y, PointerButton::kSecondary);
    const float result = window.host.popups.back().size.height;
    window.root.OnPopupClosed();
    return result;
  };
  const float one = height(10);
  CHECK(height(30) > one);
  inner.clear();
  CHECK(height(10) > one);
}

TEST_CASE("a ContextMenu takes the size and the growth of its child") {
  Probed child(50, 20);
  Probe* probe = child.probe;
  TestWindow window(
    Row({}, ContextMenu(Grow(std::move(child.element)), [] { return std::vector<MenuItem>{}; })));
  window.Paint(300, 200);
  CHECK(probe->bounds() == Rect{.width = 300, .height = 200});
}

TEST_CASE("disabled items are skipped by the keys, the pointer and typing") {
  Fixture f;
  f.items = {f.Item("aa"), f.Item("ab"), f.Item("ac"), f.Item("ad")};
  f.items[0].disabled = true;
  f.items[2].disabled = true;
  f.items[3].disabled = true;
  f.items.push_back(f.Item("b"));
  TestWindow& popup = f.Open();
  const auto enter = [&] {
    Down(popup, Key::kEnter);
    const std::vector<std::string> chosen = std::exchange(f.chosen, {});
    f.Open();
    return chosen;
  };
  const auto after = [&](const std::vector<Key>& keys) {
    for (const Key key : keys) {
      Down(popup, key);
    }
    return enter();
  };
  CHECK(after({Key::kDown}) == std::vector<std::string>{"ab"});
  CHECK(after({Key::kUp}) == std::vector<std::string>{"b"});
  CHECK(after({Key::kHome, Key::kUp}) == std::vector<std::string>{"ab"});
  CHECK(after({Key::kEnd, Key::kDown}) == std::vector<std::string>{"b"});
  CHECK(after({Key::kDown, Key::kDown}) == std::vector<std::string>{"b"});
  CHECK(after({Key::kPageDown}) == std::vector<std::string>{"b"});
  CHECK(after({Key::kPageUp}) == std::vector<std::string>{"ab"});
  popup.root.OnKey({.key = Key::kA, .text = "a"});
  popup.root.OnKey({.key = Key::kA, .text = "a"});
  CHECK(enter() == std::vector<std::string>{"ab"});

  const int closed = f.closed();
  f.PaintPopup();
  Click(popup, RowMiddle(0));
  CHECK(Marked(f.PaintPopup()).height == 0);
  CHECK(f.closed() == closed);
  CHECK(f.chosen.empty());
}

TEST_CASE("a menu with only disabled items can be opened and closed") {
  Fixture f;
  for (MenuItem& item : f.items) {
    item.disabled = true;
  }
  TestWindow& popup = f.Open();
  for (const Key key : {Key::kDown, Key::kUp, Key::kHome, Key::kEnd, Key::kPageDown, Key::kEnter}) {
    Down(popup, key);
  }
  popup.root.OnKey({.key = Key::kUnknown, .text = "o"});
  CHECK(Marked(f.PaintPopup()).height == 0);
  CHECK(f.closed() == 0);
  Down(popup, Key::kEscape);
  CHECK(f.closed() == 1);
}

TEST_CASE("disabled labels are grey, and a separator is a line that cannot be chosen") {
  Fixture f;
  f.items[0].disabled = true;
  f.items[0].separator_before = true;  // Not drawn above the first item.
  f.items[2].separator_before = true;
  TestWindow& popup = f.Open();
  const Frame frame = f.PaintPopup();
  const std::vector<GlyphRun> runs = Runs(frame);
  REQUIRE(runs.size() == 3);
  CHECK(runs[0].color == kLightTheme.disabled_text);
  CHECK(runs[1].color == kLightTheme.text);
  std::vector<Rect> lines;
  for (const FrameItem& item : frame.items) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    if (rect != nullptr && rect->fill == kLightTheme.surface_border) {
      lines.push_back(rect->rect);
    }
  }
  REQUIRE(lines.size() == 1);
  CHECK(lines[0].height == style::kSeparatorWidth);
  Click(popup, lines[0].y);
  CHECK(f.closed() == 0);
  Down(popup, Key::kEnd);
  Down(popup, Key::kUp);
  Down(popup, Key::kEnter);
  CHECK(f.chosen == std::vector<std::string>{"two"});
}

TEST_CASE("a menu is as wide as its longest label within limits, and a long one scrolls") {
  Fixture f;
  f.items = {f.Item(std::string(20, 'm'))};
  f.RightClick();
  CHECK(f.window.host.popups.back().size.width ==
        doctest::Approx(TextSize(std::string(20, 'm')).width +
                        (2 * (style::kOptionPadding + style::kPopupPadding)))
          .epsilon(0.01));
  f.window.root.OnPopupClosed();
  f.items = {f.Item(std::string(200, 'm'))};
  f.RightClick();
  CHECK(f.window.host.popups.back().size.width == style::kMenuMaxWidth);
  CHECK(f.window.host.popups.back().size.height > RowHeight() + (2 * style::kPopupPadding) + 1);
  f.window.root.OnPopupClosed();
  f.items.assign(100, f.Item("x"));
  f.items.back() = f.Item("last");
  TestWindow& popup = f.Open();
  CHECK(f.window.host.popups.back().size.height == style::kPopupMaxHeight);
  Down(popup, Key::kEnd);
  f.PaintPopup();
  Down(popup, Key::kEnter);
  CHECK(f.chosen == std::vector<std::string>{"last"});
}

TEST_CASE("a menu shows the shortcuts of its items at its end, in room of their own") {
  Fixture f;
  f.items = {f.Item("Copy the name"), f.Item("Paste")};
  f.items[0].shortcut = Shortcut{.control = true, .key = "c"};
  f.items[1].shortcut = Shortcut{.key = "F5"};
  f.items[1].disabled = true;
  TestWindow& popup = f.Open();
  const Size size = f.window.host.popups.back().size;
  constexpr float kEdge = style::kOptionPadding + style::kPopupPadding;
  CHECK(size.width == doctest::Approx(TextSize("Copy the name").width + style::kMenuShortcutGap +
                                      TextSize("Ctrl + C").width + (2 * kEdge))
                        .epsilon(0.02));
  const std::vector<GlyphRun> runs = Runs(popup.Paint(size.width, size.height));
  REQUIRE(runs.size() == 4);
  CHECK(runs[1].color == kLightTheme.secondary_text);
  CHECK(runs[1].origin.x + TextSize("Ctrl + C").width ==
        doctest::Approx(size.width - kEdge).epsilon(0.02));
  CHECK(runs[3].color == kLightTheme.disabled_text);
}

TEST_CASE("a check mark has room before all labels once an item can be checked") {
  const auto ticks = [](const Frame& frame) {
    std::vector<Stroke> strokes;
    for (const FrameItem& item : frame.items) {
      if (const auto* stroke = std::get_if<Stroke>(&item)) {
        strokes.push_back(*stroke);
      }
    }
    return strokes;
  };
  Fixture f;
  f.Open();
  const float left = Runs(f.PaintPopup())[0].origin.x;
  CHECK(ticks(f.PaintPopup()).empty());
  f.window.root.OnPopupClosed();
  f.items[0].checked = false;
  f.items[1].checked = true;
  TestWindow& popup = f.Open();
  const Frame frame = f.PaintPopup();
  const std::vector<GlyphRun> runs = Runs(frame);
  REQUIRE(runs.size() == 3);
  for (const GlyphRun& run : runs) {
    CHECK(run.origin.x == left + style::kIconSize + style::kIconGap);
  }
  // The two lines of a tick, in the second row.
  const std::vector<Stroke> tick = ticks(frame);
  REQUIRE(tick.size() == 2);
  CHECK(tick[0].color == kLightTheme.text);
  CHECK(tick[0].from.y > RowMiddle(0) + (RowHeight() / 2));
  CHECK(tick[0].from.y < RowMiddle(2) - (RowHeight() / 2));
  // It is only shown: the app changes it.
  Click(popup, RowMiddle(1));
  CHECK(f.chosen == std::vector<std::string>{"two"});
  CHECK(f.items[1].checked == true);
}

TEST_CASE("a destructive item has the color of an error, unless it is marked or disabled") {
  Fixture f;
  f.items[1].destructive = true;
  f.items[1].checked = true;
  f.items[1].shortcut = Shortcut{.key = "Delete"};
  f.items[2].destructive = true;
  f.items[2].disabled = true;
  TestWindow& popup = f.Open();
  Frame frame = f.PaintPopup();
  std::vector<GlyphRun> runs = Runs(frame);
  REQUIRE(runs.size() == 4);
  CHECK(runs[0].color == kLightTheme.text);
  CHECK(runs[1].color == kLightTheme.error);
  CHECK(runs[2].color == kLightTheme.secondary_text);
  CHECK(runs[3].color == kLightTheme.disabled_text);
  Down(popup, Key::kDown);
  Down(popup, Key::kDown);
  frame = f.PaintPopup();
  CHECK(Marked(frame).height > 0);
  runs = Runs(frame);
  CHECK(runs[1].color == kLightTheme.on_accent);
  CHECK(runs[2].color == kLightTheme.on_accent);
}

TEST_CASE("nothing runs for a menu whose widget has gone") {
  Fixture f;
  TestWindow& popup = f.Open();
  f.shown.set(false);
  CHECK(f.closed() == 1);
  Click(popup, RowMiddle(1));
  CHECK(f.chosen.empty());
}

TEST_CASE("an item may remove the widget that has the menu") {
  Fixture f;
  f.items = {{.label = "remove", .on_click = [&f] {
                f.shown.set(false);
                f.chosen.emplace_back("removed");
              }}};
  TestWindow& popup = f.Open();
  Click(popup, RowMiddle(0));
  CHECK(f.chosen == std::vector<std::string>{"removed"});
  CHECK(f.closed() == 1);
  f.window.Paint(300, 200);
}

TEST_CASE("an item may open a dialog, and a dialog that opens closes a menu") {
  const Signal<bool> open{false};
  int chosen = 0;
  TestWindow window(Column({},
                           ContextMenu(Probed(100, 20).element,
                                       [&] {
                                         return std::vector<MenuItem>{
                                           {.label = "ask", .on_click = [&] {
                                              ++chosen;
                                              open.set(true);
                                            }}};
                                       }),
                           Dialog({.open = open}, [] { return Text("sure?"); })));
  window.root.OnFocusChange(true);
  window.Paint(300, 200);
  Send(window, PointerAction::kPress, 10, 10, PointerButton::kSecondary);
  std::optional<TestWindow> shown;
  TestWindow& popup = Show(window, shown);
  SUBCASE("chosen") {
    Click(popup, RowMiddle(0));
    CHECK(chosen == 1);
    CHECK(open.Peek());
  }
  SUBCASE("opened by the app") {
    open.set(true);
    Click(popup, RowMiddle(0));
    CHECK(chosen == 0);
  }
  CHECK(window.host.popups_closed == 1);
  window.Paint(300, 200);
}

TEST_CASE("in a dialog a request stays within it") {
  const Signal<bool> open{true};
  Log log;
  int outer = 0;
  TestWindow window(ContextMenu(
    Column({}, Dialog({.open = open},
                      [&log] { return Element(std::make_unique<Control>(&log, "inside")); })),
    [&outer] {
      ++outer;
      return std::vector<MenuItem>{{.label = "outer"}};
    }));
  window.root.OnFocusChange(true);
  window.Paint(400, 300);
  Down(window, Key::kMenu);
  Send(window, PointerAction::kPress, 1, 1, PointerButton::kSecondary);
  Send(window, PointerAction::kPress, 200, 150, PointerButton::kSecondary);
  CHECK(outer == 0);
  CHECK(window.host.popups.empty());
}

TEST_CASE("a menu follows where it was asked for, and closes when that is out of sight") {
  Probed below(0, 300);
  TestWindow window(Scroll(Column(
    {.align = Align::kStart},
    ContextMenu(Probed(100, 80).element, [] { return std::vector<MenuItem>{{.label = "one"}}; }),
    std::move(below.element))));
  window.root.OnFocusChange(true);
  window.Paint(300, 100);
  Send(window, PointerAction::kPress, 10, 50, PointerButton::kSecondary);
  REQUIRE(window.host.popups.size() == 1);
  const auto scroll = [&window](float by) {
    window.root.OnScroll({.position = {.x = 10, .y = 10}, .delta = {.y = by}});
    window.Paint(300, 100);
  };
  scroll(30);
  REQUIRE(window.host.moves.size() == 1);
  CHECK(window.host.moves[0] == Rect{.x = 10, .y = 20, .width = 1, .height = 1});
  CHECK(window.host.popups_closed == 0);
  scroll(30);  // The widget is still seen, the place in it is not.
  CHECK(window.host.popups_closed == 1);
}

TEST_CASE("nothing is hovered while a menu is open, and then what the pointer is over") {
  Fixture f;
  f.Open();
  f.window.Paint(300, 200);
  f.log.clear();
  f.window.root.TrackPointer({.x = 10, .y = 100});
  f.window.Paint(300, 200);
  CHECK(f.log.empty());
  SUBCASE("beside the widget") {
    Down(*f.popup, Key::kEscape);
    f.window.Paint(300, 200);
    CHECK(f.log.empty());
  }
  SUBCASE("on the widget") {
    f.window.root.TrackPointer({.x = 10, .y = 10});
    Down(*f.popup, Key::kEscape);
    f.window.Paint(300, 200);
    CHECK(f.log == Log{"child over"});
  }
}

TEST_CASE("a menu that a key opens during a press ends the press") {
  Fixture f;
  Send(f.window, PointerAction::kMove, 10, 10);
  Press(f.window, 10, 10);
  f.log.clear();
  Down(f.window, Key::kMenu);
  REQUIRE(f.window.host.popups.size() == 1);
  // The release does not come here.
  CHECK(f.log == Log{"child leave"});
}

TEST_CASE("a closed menu keeps nothing of its items") {
  Fixture f;
  const auto held = std::make_shared<int>(0);
  f.items[1].on_click = [held] { ++*held; };
  TestWindow& popup = f.Open();
  f.items.clear();
  CHECK(held.use_count() == 2);
  Down(popup, Key::kDown);
  Down(popup, Key::kDown);
  SUBCASE("after a choice") {
    Down(popup, Key::kEnter);
    CHECK(*held == 1);
  }
  SUBCASE("after Escape") {
    Down(popup, Key::kEscape);
    CHECK(*held == 0);
  }
  CHECK(held.use_count() == 1);
}

}  // namespace
}  // namespace mimikit
