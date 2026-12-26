// Popover.

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "core/accessibility.hpp"
#include "core/text_input.hpp"
#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

constexpr float kWidth = 400;
constexpr float kHeight = 300;
constexpr float kPadding = 8;  // The default.
constexpr float kGap = style::kPopoverGap;
constexpr float kMargin = style::kPopoverMargin;

Frame Paint(TestWindow& window) { return window.Paint(kWidth, kHeight); }

void Click(TestWindow& window, float x, float y) {
  Press(window, x, y);
  Release(window, x, y);
}

void Letter(TestWindow& window, const std::string& letter) {
  window.root.OnKey({.text = letter, .symbol = letter});
}

// Returns the panel that is painted last, which follows its shadow.
std::optional<Rect> Panel(const Frame& frame) {
  std::optional<Rect> panel;
  for (const FrameItem& item : frame.items) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    if (rect != nullptr && rect->blur > 0) {
      panel = rect->rect;
    }
  }
  return panel;
}

// Shows an anchor of 40 by 20 at `place`, and returns the panel of its popover, whose content is as
// large as given.
Rect PanelAt(Point place, Size content, PopoverSide side, Align align = Align::kStart) {
  TestWindow window(
    Box({.padding = {.left = place.x, .top = place.y},
         .horizontal = Align::kStart,
         .vertical = Align::kStart},
        Popover({.open = Signal(true), .side = side, .align = align}, Probed(40, 20).element,
                [content] { return Probed(content.width, content.height).element; })));
  return Panel(Paint(window)).value_or(Rect{});
}

TEST_CASE("a popover is beside its anchor, and goes to the other side without room") {
  const Size size{.width = 84, .height = 34};  // 100 by 50 with the padding.
  CHECK(PanelAt({100, 100}, size, PopoverSide::kBelow) == Rect{100, 120 + kGap, 100, 50});
  CHECK(PanelAt({100, 100}, size, PopoverSide::kAbove) == Rect{100, 50 - kGap, 100, 50});
  CHECK(PanelAt({100, 100}, size, PopoverSide::kRight) == Rect{140 + kGap, 100, 100, 50});
  CHECK(PanelAt({200, 100}, size, PopoverSide::kLeft) == Rect{100 - kGap, 100, 100, 50});

  CHECK(PanelAt({100, 250}, size, PopoverSide::kBelow) == Rect{100, 200 - kGap, 100, 50});
  CHECK(PanelAt({100, 10}, size, PopoverSide::kAbove) == Rect{100, 30 + kGap, 100, 50});
  CHECK(PanelAt({300, 100}, size, PopoverSide::kRight) == Rect{200 - kGap, 100, 100, 50});

  CHECK(PanelAt({100, 100}, size, PopoverSide::kBelow, Align::kCenter).x == 70);
  CHECK(PanelAt({100, 100}, size, PopoverSide::kBelow, Align::kEnd).x == 40);
  CHECK(PanelAt({100, 100}, {4, 4}, PopoverSide::kBelow, Align::kStretch) ==
        Rect{100, 120 + kGap, 40, 20});
}

TEST_CASE("a popover stays in the window, and is no larger than the room beside its anchor") {
  CHECK(PanelAt({350, 100}, {84, 34}, PopoverSide::kBelow).x == kWidth - kMargin - 100);
  const Rect high = PanelAt({100, 100}, {84, 1000}, PopoverSide::kAbove);  // More room below.
  CHECK(high.y == 120 + kGap);
  CHECK(high.y + high.height == kHeight - kMargin);
  const Rect wide = PanelAt({100, 100}, {1000, 34}, PopoverSide::kBelow);
  CHECK(wide.x == kMargin);
  CHECK(wide.width == kWidth - (2 * kMargin));
}

TEST_CASE("a popover over an anchor that fills the window still has room") {
  TestWindow window(Popover({.open = Signal(true)}, Probed(kWidth, kHeight).element,
                            [] { return Probed(80, 40).element; }));
  const Rect panel = Panel(Paint(window)).value_or(Rect{});
  CHECK(panel.height == 40 + (2 * kPadding));
  CHECK(panel.y + panel.height == kHeight - kMargin);
}

// Two buttons, "anchor" with a popover that has "inside", and "other" below it.
struct Two {
  explicit Two(bool takes_focus) : takes_focus(takes_focus) { Paint(window); }

  Element Counting(const std::string& name, int& count) {
    return Button({.label = name, .on_click = [&count] { ++count; }});
  }

  bool takes_focus;
  Signal<bool> open{false};
  int anchor = 0;
  int other = 0;
  int inside = 0;
  int built = 0;
  int escapes = 0;
  TestWindow window{Shortcuts(
    {.shortcuts = {{.keys = {.key = "Escape"}, .on_press = [this] { ++escapes; }}}},
    Column({.gap = 200, .align = Align::kStart},
           Popover({.open = open,
                    .takes_focus = takes_focus,
                    .shortcuts = {{.keys = {.key = "j"}, .on_press = [this] { inside += 10; }}}},
                   Counting("anchor", anchor),
                   [this] {
                     ++built;
                     return Counting("inside", inside);
                   }),
           Counting("other", other)))};
};

TEST_CASE("a popover that takes the focus has all input, and gives the focus back") {
  Two t(true);
  t.window.root.OnFocusChange(true);
  Down(t.window, Key::kTab);
  Paint(t.window);
  t.open.set(true);
  const Rect panel = Panel(Paint(t.window)).value_or(Rect{});
  CHECK(t.built == 1);

  SUBCASE("its first widget has the focus") {
    Down(t.window, Key::kEnter);
    CHECK(t.inside == 1);
    Letter(t.window, "j");
    CHECK(t.inside == 11);
  }
  SUBCASE("a click in it") {
    Click(t.window, panel.x + kPadding + 5, panel.y + kPadding + 5);
    CHECK(t.inside == 1);
    CHECK(t.open.Peek());
  }
  SUBCASE("Escape closes it and nothing else") {
    Down(t.window, Key::kEscape);
    CHECK(!t.open.Peek());
    t.window.root.OnKey({.key = Key::kEscape, .repeated = true});
    CHECK(t.escapes == 0);
    CHECK(!Panel(Paint(t.window)));
    Down(t.window, Key::kEnter);
    CHECK(t.anchor == 1);
  }
  SUBCASE("a press beside it only closes it") {
    Click(t.window, 10, 240);
    CHECK(!t.open.Peek());
    CHECK(t.other == 0);
    Paint(t.window);
    Down(t.window, Key::kEnter);
    CHECK(t.anchor == 1);
  }
}

TEST_CASE("a popover that leaves the focus takes only the pointer") {
  Two t(false);
  t.window.root.OnFocusChange(true);
  Down(t.window, Key::kTab);
  Paint(t.window);
  t.open.set(true);
  const Rect panel = Panel(Paint(t.window)).value_or(Rect{});

  SUBCASE("a click in it leaves the focus in the anchor") {
    Click(t.window, panel.x + kPadding + 5, panel.y + kPadding + 5);
    CHECK(t.inside == 1);
    Paint(t.window);
    t.window.host.RunTasks();
    CHECK(t.open.Peek());
    Down(t.window, Key::kEnter);
    CHECK(t.anchor == 1);
  }
  SUBCASE("its keys come through the anchor") {
    Letter(t.window, "j");
    CHECK(t.inside == 10);
    Down(t.window, Key::kEscape);
    CHECK(!t.open.Peek());
    CHECK(t.escapes == 0);
    Down(t.window, Key::kEscape);
    CHECK(t.escapes == 1);
    Letter(t.window, "j");
    CHECK(t.inside == 10);
  }
  SUBCASE("a press beside it closes it and does what it does") {
    Click(t.window, 10, 230);
    CHECK(t.other == 1);
    CHECK(!t.open.Peek());
  }
  SUBCASE("a click on the anchor leaves it open") {
    Click(t.window, 5, 5);
    CHECK(t.anchor == 1);
    CHECK(t.open.Peek());
  }
  SUBCASE("Tab passes it over, and closes it") {
    Down(t.window, Key::kTab);
    Paint(t.window);
    t.window.host.RunTasks();
    CHECK(!t.open.Peek());
    Down(t.window, Key::kEnter);
    CHECK(t.other == 1);
  }
  SUBCASE("what it is in can go while the pointer is on it") {
    t.window.root.OnPointer({.position = {.x = panel.x + 12, .y = panel.y + 12}});
    Press(t.window, panel.x + 12, panel.y + 12);
    t.open.set(false);
    Release(t.window, panel.x + 12, panel.y + 12);
    CHECK(t.inside == 0);
    CHECK(!Panel(Paint(t.window)));
  }
}

TEST_CASE("a click in a popover reads what an input method was composing") {
  const Signal<std::string> value{std::string()};
  const Signal<bool> open{true};
  std::string read;
  TestWindow window(
    Popover({.open = open, .takes_focus = false}, TextField({.value = value}), [&read, value] {
      return Button({.label = "take", .on_click = [&read, value] {
                       read = value.Peek();
                       value.set("taken");
                     }});
    }));
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  const Rect panel = Panel(Paint(window)).value_or(Rect{});
  window.root.OnTextInput({.preedit = "vi\u1ec7t"});
  Press(window, panel.x + kPadding + 5, panel.y + kPadding + 5);
  CHECK(value.Peek() == "vi\u1ec7t");
  CHECK(window.host.text_input != nullptr);
  Release(window, panel.x + kPadding + 5, panel.y + kPadding + 5);
  CHECK(read == "vi\u1ec7t");
  CHECK(value.Peek() == "taken");
  window.root.OnTextInput({.commit = "!"});
  CHECK(value.Peek() == "taken!");
}

TEST_CASE("a list in a popover selects after what an input method was composing") {
  const Signal<std::string> value{std::string()};
  const Signal<bool> open{true};
  const Signal<std::optional<std::string>> selected{std::nullopt};
  const Effect complete([value, selected] {
    if (selected.get()) {
      value.set(value.Peek() + "@" + *selected.Peek());
    }
  });
  TestWindow window(
    Popover({.open = open, .takes_focus = false}, TextField({.value = value}), [selected] {
      return Box(
        {.width = 100, .height = 60},
        ListView(
          std::vector<std::string>{"1", "2"}, [](const std::string& item) { return item; },
          [](const Signal<std::string>& item) { return Text(item); }, {.selected = selected}));
    }));
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  const Rect panel = Panel(Paint(window)).value_or(Rect{});
  window.root.OnTextInput({.preedit = "vi\u1ec7t"});
  Press(window, panel.x + kPadding + 5, panel.y + kPadding + 5);
  CHECK(value.Peek() == "vi\u1ec7t@1");
}

TEST_CASE("closing a popover ends the composition in it first") {
  const Signal<std::string> value{std::string()};
  const Signal<bool> open{true};
  std::string saved;
  const Effect save([&saved, value, open] {
    if (!open.get()) {
      saved = value.Peek();
    }
  });
  TestWindow window(Popover({.open = open}, Probed(40, 20).element,
                            [value] { return TextField({.value = value}); }));
  window.root.OnFocusChange(true);
  Paint(window);
  window.root.OnTextInput({.preedit = "vi\u1ec7t"});
  SUBCASE("for a press beside it") { Press(window, 390, 290); }
  SUBCASE("for Escape") { Down(window, Key::kEscape); }
  CHECK(!open.Peek());
  CHECK(saved == "vi\u1ec7t");
}

TEST_CASE("a press beside a dialog closes only the card that is open in it") {
  const Signal<bool> dialog{true};
  const Signal<bool> card{true};
  TestWindow window(Dialog({.open = dialog, .close_on_press_outside = true}, [card] {
    return Popover({.open = card, .takes_focus = false},
                   TextField({.value = Signal<std::string>("")}), [] { return Text("x"); });
  }));
  window.root.OnFocusChange(true);
  Paint(window);
  Click(window, 5, 5);
  CHECK(!card.Peek());
  CHECK(dialog.Peek());
  Paint(window);
  Click(window, 5, 5);
  CHECK(!dialog.Peek());
}

TEST_CASE("a popover follows its anchor in a Scroll, and hides with it") {
  const auto shown = [](bool takes_focus) {
    TestWindow window(Column(
      {},
      Box({.height = 100}, Scroll(Column({.align = Align::kStart}, Probed(40, 50).element,
                                         Popover({.open = Signal(true), .takes_focus = takes_focus},
                                                 Probed(40, 20).element, [] { return Text("x"); }),
                                         Probed(40, 300).element)))));
    std::vector<std::optional<Rect>> panels{Panel(Paint(window))};
    window.root.OnPointer({.position = {.x = 5, .y = 5}});
    window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 30}});
    panels.push_back(Panel(Paint(window)));
    window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 100}});
    panels.push_back(Panel(Paint(window)));
    return panels;
  };
  const std::vector<std::optional<Rect>> card = shown(false);
  REQUIRE(card[0]);
  CHECK(card[0]->y == 70 + kGap);
  REQUIRE(card[1]);
  CHECK(card[1]->y == 40 + kGap);
  CHECK(!card[2]);
  // Nothing below a modal one scrolls.
  CHECK(shown(true)[2] == shown(true)[0]);
}

TEST_CASE("a popover is over what its dialog holds, and below a dialog that opens later") {
  const Signal<bool> dialog{false};
  const Signal<bool> open{true};
  int inside = 0;
  TestWindow window(Column(
    {.align = Align::kStart},
    Popover({.open = open, .takes_focus = false}, Text("anchor"),
            [&inside] { return Button({.label = "inside", .on_click = [&inside] { ++inside; }}); }),
    Dialog({.open = dialog}, [] { return Text("dialog"); })));
  const Rect panel = Panel(Paint(window)).value_or(Rect{});
  const Point at{.x = panel.x + kPadding + 5, .y = panel.y + kPadding + 5};
  dialog.set(true);
  Paint(window);
  Click(window, at.x, at.y);
  CHECK(inside == 0);
  CHECK(open.Peek());
  dialog.set(false);
  Paint(window);
  Click(window, at.x, at.y);
  CHECK(inside == 1);
}

TEST_CASE("popovers in a dialog and in each other close from the inside out") {
  const Signal<bool> dialog{true};
  const Signal<bool> outer{true};
  const Signal<bool> inner{true};
  bool takes_focus = true;
  SUBCASE("that take the focus") {}
  SUBCASE("whose inner one does not") { takes_focus = false; }
  TestWindow window(Dialog({.open = dialog}, [&, outer, inner] {
    return Popover({.open = outer}, Text("a"), [&, inner] {
      return Popover({.open = inner, .takes_focus = takes_focus}, Button({.label = "b"}),
                     [] { return Button({.label = "c"}); });
    });
  }));
  window.root.OnFocusChange(true);
  Paint(window);
  Paint(window);
  Down(window, Key::kEscape);
  CHECK(!inner.Peek());
  CHECK(outer.Peek());
  Paint(window);
  Down(window, Key::kEscape);
  CHECK(!outer.Peek());
  CHECK(dialog.Peek());
  Paint(window);
  Down(window, Key::kEscape);
  CHECK(!dialog.Peek());
}

TEST_CASE("a popover goes with its anchor, also with a popover and a dialog in it") {
  const Signal<bool> there{true};
  const Signal<bool> open{true};
  bool takes_focus = true;
  SUBCASE("that takes the focus") {}
  SUBCASE("that does not") { takes_focus = false; }
  TestWindow window(If(there, [&, open] {
    return Popover({.open = open, .takes_focus = takes_focus}, Text("a"), [open] {
      return Popover({.open = open, .takes_focus = false}, Text("b"),
                     [open] { return Dialog({.open = open}, [] { return Text("c"); }); });
    });
  }));
  Paint(window);
  there.set(false);
  CHECK(!Panel(Paint(window)));
  Click(window, 5, 5);
  there.set(true);
  CHECK(Panel(Paint(window)));
}

TEST_CASE("assistive technology finds a popover, and can use one that takes no focus") {
  int clicks = 0;
  bool takes_focus = true;
  SUBCASE("a modal one") {}
  SUBCASE("a card") { takes_focus = false; }
  TestWindow window(Popover(
    {.open = Signal(true), .takes_focus = takes_focus, .accessible_name = "Suggestions"}, Text("a"),
    [&clicks] { return Button({.label = "b", .on_click = [&clicks] { ++clicks; }}); }));
  Paint(window);
  bool found = false;
  AccessibleId button;
  for (const AccessibleNode& node : window.root.GetAccessibleTree().nodes) {
    if (node.name == "Suggestions") {
      found = true;
      CHECK(node.role == Role::kDialog);
      CHECK(node.states.modal == takes_focus);
    } else if (node.name == "b") {
      button = node.id;
    }
  }
  CHECK(found);
  CHECK(window.root.Perform(button, {.kind = AccessibleAction::Kind::kClick}));
  CHECK(clicks == 1);
}

TEST_CASE("a card stays while a layer that belongs to it has the focus") {
  const Signal<bool> open{true};
  const Signal<bool> asking{false};
  bool dialog = true;
  SUBCASE("a dialog") {}
  SUBCASE("a popover") { dialog = false; }
  TestWindow window(
    Popover({.open = open, .takes_focus = false}, TextField({}), [&dialog, asking] -> Element {
      if (dialog) {
        return Column({}, Text("a"),
                      Dialog({.open = asking}, [] { return Button({.label = "b"}); }));
      }
      return Popover({.open = asking}, Text("a"), [] { return Button({.label = "b"}); });
    }));
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  const auto settle = [&window] {
    Paint(window);
    window.host.RunTasks();
    Paint(window);
  };
  settle();
  asking.set(true);
  settle();
  CHECK(open.Peek());
  CHECK(asking.Peek());
  Down(window, Key::kEscape);
  settle();
  CHECK(!asking.Peek());
  CHECK(open.Peek());
  CHECK(window.host.text_input != nullptr);
}

TEST_CASE("a press before a popover was shown does not close it") {
  const Signal<bool> open{false};
  TestWindow window(Popover({.open = open}, Button({.label = "a"}), [] { return Text("b"); }));
  Paint(window);
  open.set(true);
  Click(window, 5, 5);
  CHECK(open.Peek());
  Paint(window);
  Click(window, 5, 5);
  CHECK(!open.Peek());
}

TEST_CASE("a context menu opens in a card, and leaves the focus") {
  const Signal<std::string> value{std::string()};
  std::string read;
  TestWindow window(Popover({.open = Signal(true), .takes_focus = false},
                            TextField({.value = value}), [&read, value] {
                              return ContextMenu(Text("mail"), [&read, value] {
                                read = value.Peek();
                                return std::vector<MenuItem>{{.label = "Copy"}};
                              });
                            }));
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  const Rect panel = Panel(Paint(window)).value_or(Rect{});
  const Point at{.x = panel.x + kPadding + 2, .y = panel.y + kPadding + 2};
  window.root.OnTextInput({.preedit = "vi\u1ec7t"});
  window.root.OnPointer({.position = at});
  window.root.OnPointer(
    {.action = PointerAction::kPress, .position = at, .button = PointerButton::kSecondary});
  CHECK(window.host.popups.size() == 1);
  CHECK(read == "vi\u1ec7t");
  window.root.OnPopupClosed();
  window.root.OnTextInput({.commit = "a"});
  CHECK(value.Peek() == "vi\u1ec7ta");
  CHECK(window.host.text_input != nullptr);
}

TEST_CASE("a card closes for a focus that left before it was shown, but not for one that is back") {
  const Signal<bool> open{false};
  const Signal<int> made{0};
  const FocusHandle focus;
  TestWindow window(Column(
    {},
    Popover(
      {.open = open, .takes_focus = false},
      Column({}, For([made] { return std::vector<int>{made.get()}; }, [](int id) { return id; },
                     [focus](const Signal<int>&) { return TextField({.focus = focus}); })),
      [] { return Text("b"); }),
    Button({.label = "a"})));
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  Paint(window);
  open.set(true);
  bool stays = false;
  SUBCASE("it left") { Down(window, Key::kTab); }
  SUBCASE("it is back") {
    stays = true;
    Paint(window);
    const Batch batch;
    made.set(1);
    focus.Focus();
  }
  Paint(window);
  window.host.RunTasks();
  CHECK(open.Peek() == stays);
}

}  // namespace
}  // namespace mimikit
