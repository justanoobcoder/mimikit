#include "ui/tooltip.hpp"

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
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "scene/frame.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

using std::chrono::milliseconds;

// The box of the tooltip in `frame`, or nothing. It is the only thing filled like a surface in a
// window without dialogs.
std::optional<Rect> TipIn(const Frame& frame) {
  for (const FrameItem& item : frame.items) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    if (rect != nullptr && rect->fill == kLightTheme.surface) {
      return rect->rect;
    }
  }
  return std::nullopt;
}

// A window of 300 by 200 with `content`.
struct Fixture {
  explicit Fixture(Element content) : window(std::move(content)) {
    window.root.OnFocusChange(true);
    Paint();
  }

  Frame Paint() { return window.Paint(300, 200); }
  void Move(float x, float y) { Send(window, PointerAction::kMove, x, y); }
  void Wait(int ms) { window.host.now += milliseconds(ms); }
  // Moves to the point and rests there until a tooltip would show.
  std::optional<Rect> Rest(float x, float y) {
    Move(x, y);
    Paint();
    Wait(500);
    return TipIn(Paint());
  }
  std::size_t timers() const { return window.host.wakeups.size(); }

  TestWindow window;
};

// A Control of 40 by 20 with a tooltip, at the top left.
Element Tipped(Log* log, Prop<std::string> text) {
  return Column({.align = Align::kStart},
                Tooltip(Element(std::make_unique<Control>(log, "child")), std::move(text)));
}

TEST_CASE("a tooltip shows once the pointer has rested for half a second") {
  Log log;
  Fixture f(Tipped(&log, "tip"));
  f.Move(10, 10);
  REQUIRE(f.timers() == 1);
  CHECK(f.window.host.wakeups[0] == f.window.host.now + milliseconds(500));
  f.Wait(499);
  CHECK_FALSE(TipIn(f.Paint()));
  CHECK(f.timers() == 1);
  f.Wait(1);
  const std::optional<Rect> box = TipIn(f.Paint());
  REQUIRE(box);
  CHECK(box->y == 20 + style::kTooltipGap);
  CHECK(box->x + (box->width / 2) == doctest::Approx(20));  // Centred on the child.

  // Once shown, nothing asks for a frame, also while the pointer moves on the child.
  const int invalidations = f.window.host.invalidations;
  f.Move(12, 12);
  f.Move(14, 10);
  CHECK(f.window.host.invalidations == invalidations);
  CHECK(f.timers() == 1);
  CHECK(TipIn(f.Paint()) == box);
}

TEST_CASE("a moving pointer starts the delay again, with one timer at a time") {
  Log log;
  Fixture f(Tipped(&log, "tip"));
  const auto start = f.window.host.now;
  for (int i = 0; i < 40; ++i) {
    f.Move(static_cast<float>(5 + (i % 2)), 10);
    f.Wait(10);
  }
  CHECK(f.timers() == 1);
  f.Wait(100);  // The timer of the first move.
  CHECK_FALSE(TipIn(f.Paint()));
  REQUIRE(f.timers() == 2);
  CHECK(f.window.host.wakeups[1] == start + milliseconds(890));
  f.Wait(390);
  CHECK(TipIn(f.Paint()));
  CHECK(f.timers() == 2);

  // In and out of the child piles up none either.
  for (int i = 0; i < 40; ++i) {
    f.Move(10, 10);
    f.Move(100, 100);
  }
  CHECK(f.timers() == 3);
}

TEST_CASE("leaving, a press, a key and the wheel hide a tooltip until the pointer comes back") {
  Log log;
  Fixture f(Tipped(&log, "tip"));
  REQUIRE(f.Rest(10, 10));
  const int invalidations = f.window.host.invalidations;
  bool stays_away = true;
  SUBCASE("the pointer leaves the child") {
    f.Move(100, 100);
    stays_away = false;
  }
  SUBCASE("the pointer leaves the window") {
    f.window.root.OnPointer({.action = PointerAction::kLeave});
    stays_away = false;
  }
  SUBCASE("a press") {
    Press(f.window, 10, 10);
    Release(f.window, 10, 10);
  }
  SUBCASE("a press of the secondary button") {
    Send(f.window, PointerAction::kPress, 10, 10, PointerButton::kSecondary);
  }
  SUBCASE("a key") { f.window.root.OnKey({.key = Key::kEscape}); }
  SUBCASE("the wheel") { f.window.root.OnScroll({.position = {.x = 10, .y = 10}}); }
  CHECK(f.window.host.invalidations > invalidations);
  CHECK_FALSE(TipIn(f.Paint()));
  const std::optional<Rect> again = f.Rest(11, 11);
  CHECK(again.has_value() != stays_away);
  f.Move(100, 100);
  CHECK(f.Rest(10, 10));
}

TEST_CASE("an empty text shows nothing, and a text is followed") {
  Log log;
  const Signal<std::string> text{std::string()};
  Fixture f(Tipped(&log, text));
  CHECK_FALSE(f.Rest(10, 10));
  int invalidations = f.window.host.invalidations;
  text.set("now");
  CHECK(f.window.host.invalidations == invalidations + 1);
  const std::optional<Rect> box = TipIn(f.Paint());
  REQUIRE(box);
  text.set("a longer one");
  const std::optional<Rect> wider = TipIn(f.Paint());
  REQUIRE(wider);
  CHECK(wider->width > box->width);
  // While it is not shown, a change paints nothing, but assistive technology reads it. The same
  // text is no change.
  f.Move(100, 100);
  f.Paint();
  invalidations = f.window.host.invalidations;
  const int changes = f.window.host.accessible_changes;
  text.set("unseen");
  CHECK(f.window.host.invalidations == invalidations);
  CHECK(f.window.host.accessible_changes == changes + 1);
}

TEST_CASE("a tooltip takes no input and leaves the hover below it") {
  Log log;
  Fixture f(Column({.align = Align::kStart},
                   Tooltip(Element(std::make_unique<Control>(&log, "above")), "tip"),
                   Element(std::make_unique<Control>(&log, "below"))));
  REQUIRE(f.Rest(10, 10));
  log.clear();
  f.Move(10, 30);  // Where the tooltip is.
  CHECK(log == Log{"above out", "below over", "below move"});
}

TEST_CASE("a tooltip wraps and stays in the window") {
  const std::string text =
    "A long explanation of what this does, which does not fit on one line at all";
  Log log;
  const auto at = [&](Align align, Justify justify) {
    return Column({.align = align, .justify = justify},
                  Tooltip(Element(std::make_unique<Control>(&log, "child")), text));
  };
  SUBCASE("at the right edge, moved to the left") {
    Fixture f(at(Align::kEnd, Justify::kStart));
    const std::optional<Rect> box = f.Rest(290, 10);
    REQUIRE(box);
    CHECK(box->width <= style::kTooltipMaxWidth);
    CHECK(box->height > TextSize("one").height * 1.5F);
    CHECK(box->x + box->width == doctest::Approx(300));
  }
  SUBCASE("at the bottom, above the child") {
    Fixture f(Grow(at(Align::kStart, Justify::kEnd)));
    const std::optional<Rect> box = f.Rest(10, 190);
    REQUIRE(box);
    CHECK(box->y + box->height == doctest::Approx(180 - style::kTooltipGap));
    CHECK(box->x == 0);
  }
}

TEST_CASE("a tooltip goes with its widget") {
  Log log;
  const Signal<bool> shown(true);
  Fixture f(Column({.align = Align::kStart}, If(shown, [&log] {
                     return Tooltip(Element(std::make_unique<Control>(&log, "child")), "tip");
                   })));
  SUBCASE("while it waits") {
    f.Move(10, 10);
    shown.set(false);
    f.Wait(500);
    CHECK_FALSE(TipIn(f.Paint()));
  }
  SUBCASE("while it shows") {
    REQUIRE(f.Rest(10, 10));
    shown.set(false);
    CHECK_FALSE(TipIn(f.Paint()));
  }
}

TEST_CASE("a nested tooltip wins, and a tooltip is nothing to layout") {
  Log log;
  auto inner = std::make_unique<Control>(&log, "inner");
  const Control* control = inner.get();
  Fixture f(Column({.align = Align::kStart},
                   Tooltip(Row({.gap = 8}, Tooltip(Element(std::move(inner)), "i"),
                               Element(std::make_unique<Control>(&log, "other"))),
                           "the outer one")));
  CHECK(control->bounds() == Rect{.width = 40, .height = 20});
  const std::optional<Rect> first = f.Rest(10, 10);
  REQUIRE(first);
  f.Move(60, 10);
  CHECK_FALSE(TipIn(f.Paint()));
  const std::optional<Rect> second = f.Rest(60, 10);
  REQUIRE(second);
  CHECK(second->width > first->width);
}

TEST_CASE("a tooltip keeps grow of its child") {
  Probed box(10, 10);
  Fixture f(Row({}, Tooltip(Grow(std::move(box.element)), "tip")));
  CHECK(box.probe->bounds().width == 300);
}

TEST_CASE("a disabled button has its tooltip") {
  Fixture f(Column({.align = Align::kStart},
                   Tooltip(Button({.label = "Save", .disabled = true}), "why not")));
  CHECK(f.Rest(10, 10));
}

TEST_CASE("a row of a list has its tooltip, also once scrolled, selectable or not") {
  std::vector<int> items(100);
  for (std::size_t i = 0; i < items.size(); ++i) {
    items[i] = static_cast<int>(i);
  }
  ListOptions<int, int> options;
  SUBCASE("selectable") { options.selected = Signal<std::optional<int>>(std::nullopt); }
  SUBCASE("not selectable") {}
  Fixture f(ListView(
    items, [](int item) { return item; },
    [](const Signal<int>& item) {
      return Tooltip(Text([item] { return std::to_string(item.get()); }), "a row");
    },
    std::move(options)));
  const float row = TextSize("0").height;

  const std::optional<Rect> first = f.Rest(10, row / 2);
  REQUIRE(first);
  CHECK(first->y == doctest::Approx(row + style::kTooltipGap).epsilon(0.05));
  // Another row is another tooltip.
  f.Move(10, row * 2.5F);
  CHECK_FALSE(TipIn(f.Paint()));
  const std::optional<Rect> third = f.Rest(10, row * 2.5F);
  REQUIRE(third);
  CHECK(third->y > first->y);
  // The wheel hides it, and the row that comes under the pointer has its own.
  f.window.root.OnScroll({.position = {.x = 10, .y = row * 2.5F}, .delta = {.y = 100}});
  CHECK_FALSE(TipIn(f.Paint()));
  CHECK(f.Rest(11, row * 2.5F));
}

using Parts = std::vector<TextPart>;

// The middle of the first line of a text at the top.
constexpr float kFirstLine = 8;

// The height of a tooltip with so many lines.
float TipHeight(int lines) {
  return (LineHeight() * static_cast<float>(lines)) + (2 * style::kTooltipPaddingY);
}

TEST_CASE("a link shows where it leads, below its line") {
  Fixture f(Column({}, RichText(Parts{{.text = "go "},
                                      {.text = "one", .link = "https://a.example"},
                                      {.text = " or "},
                                      {.text = "two", .link = "b"}},
                                {.on_link = [](const std::string&) {}})));
  CHECK_FALSE(f.Rest(5, kFirstLine));  // Beside the links.
  const float first = Width("go o");
  const std::optional<Rect> tip = f.Rest(first, kFirstLine);
  REQUIRE(tip);
  CHECK(tip->width ==
        doctest::Approx(Width("https://a.example") + (2 * style::kTooltipPaddingX)).epsilon(0.02));
  CHECK(tip->y == doctest::Approx(LineHeight() + style::kTooltipGap).epsilon(0.05));

  // Another link waits anew, and so does the first one after it.
  const float second = Width("go one or t");
  f.Move(second, kFirstLine);
  CHECK_FALSE(TipIn(f.Paint()));
  f.Wait(500);
  const std::optional<Rect> other = TipIn(f.Paint());
  REQUIRE(other);
  CHECK(other->width < tip->width);
  f.Move(first, kFirstLine);
  CHECK_FALSE(TipIn(f.Paint()));

  // A click hides it.
  REQUIRE(f.Rest(second, kFirstLine));
  Press(f.window, second, kFirstLine);
  Release(f.window, second, kFirstLine);
  CHECK_FALSE(f.Rest(second + 1, kFirstLine));
}

TEST_CASE("a link that cannot be clicked has no tooltip") {
  Fixture f(
    Column({}, RichText(Parts{{.text = "one", .link = "a"}}, {.text = {.selectable = true}})));
  CHECK_FALSE(f.Rest(5, kFirstLine));
}

TEST_CASE("the app says what the tooltip of a link shows, once for each time") {
  std::vector<std::string> asked;
  Parts answer{{.text = "host\n", .weight = 700}, {.text = "all of it"}};
  Fixture f(Column({}, Tooltip(RichText(Parts{{.text = "one", .link = "a"}, {.text = " beside"}},
                                        {.on_link = [](const std::string&) {},
                                         .link_tooltip =
                                           [&](const std::string& link) {
                                             asked.push_back(link);
                                             return answer;
                                           }}),
                               "around")));
  const std::optional<Rect> tip = f.Rest(5, kFirstLine);
  REQUIRE(tip);
  CHECK(tip->height == doctest::Approx(TipHeight(2)).epsilon(0.02));
  const std::vector<GlyphRun> runs = Runs(f.Paint());
  REQUIRE(runs.size() >= 2);
  CHECK(runs[runs.size() - 1].font != runs[runs.size() - 2].font);
  f.Move(6, kFirstLine);
  f.Paint();
  CHECK(asked == std::vector<std::string>{"a"});

  // The one around the text is for the rest of it, also where that of the link is empty.
  CHECK(f.Rest(Width("one bes"), kFirstLine));
  answer = {{.text = ""}};
  CHECK_FALSE(f.Rest(5, kFirstLine));
  CHECK(asked.size() == 2);
}

TEST_CASE("the tooltip of a link that wraps is at the line under the pointer") {
  const std::string words = "many words that need some more lines than only one of them, and more";
  Fixture f(Column(
    {}, RichText(Parts{{.text = words, .link = "a"}}, {.on_link = [](const std::string&) {}})));
  const std::optional<Rect> first = f.Rest(5, kFirstLine);
  REQUIRE(first);
  // The same link, so it goes along at once.
  f.Move(5, kFirstLine + LineHeight());
  const std::optional<Rect> second = TipIn(f.Paint());
  REQUIRE(second);
  CHECK(second->y - first->y == doctest::Approx(LineHeight()).epsilon(0.05));
}

TEST_CASE("the tooltip of a link goes when another one takes its place") {
  const Signal<Parts> parts(Parts{{.text = "one", .link = "a"}});
  Fixture f(Column({}, RichText(parts, {.on_link = [](const std::string&) {}})));
  REQUIRE(f.Rest(5, kFirstLine));
  SUBCASE("in the same letters") { parts.set(Parts{{.text = "one", .link = "b"}}); }
  SUBCASE("or none") { parts.set(Parts{{.text = "none"}}); }
  CHECK_FALSE(TipIn(f.Paint()));
}

TEST_CASE("a long link is cut") {
  const std::string link = "https://a.example/" + std::string(5000, 'x');
  Fixture f(Column(
    {}, RichText(Parts{{.text = "one", .link = link}}, {.on_link = [](const std::string&) {}})));
  const std::optional<Rect> tip = f.Rest(5, kFirstLine);
  REQUIRE(tip);
  CHECK(tip->height == doctest::Approx(TipHeight(style::kLinkTooltipLines)).epsilon(0.02));
}

TEST_CASE("the text of a link has escapes for what could hide where it leads") {
  CHECK(DefaultLinkTooltip("https://a.example/ti\u1EBFng?q=1") ==
        "https://a.example/ti\u1EBFng?q=1");
  CHECK(DefaultLinkTooltip("a\u202Eb\u200Bc\n\td\u2028") ==
        "a%E2%80%AEb%E2%80%8Bc%0A%09d%E2%80%A8");
  // It ends at a whole letter.
  const std::string start(style::kLinkTooltipBytes - 1, 'x');
  CHECK(DefaultLinkTooltip(start + "\u1EBF") == start + "\u2026");
}

TEST_CASE("a menu opens at once while a tooltip shows, and hides it") {
  const auto items = [] { return std::vector<MenuItem>{{.label = "Open"}}; };
  Fixture f(Column({.align = Align::kStart},
                   Tooltip(MenuButton({.label = "File", .items = items}), "tip")));
  REQUIRE(f.Rest(10, 10));
  Press(f.window, 10, 10);
  Release(f.window, 10, 10);
  REQUIRE(f.window.host.popups.size() == 1);
  CHECK_FALSE(TipIn(f.Paint()));
  f.window.root.OnPopupClosed();
  f.Wait(1000);
  CHECK_FALSE(TipIn(f.Paint()));  // The pointer has not moved.
}

TEST_CASE("a dialog that opens hides a tooltip, and its content has its own") {
  Log log;
  const Signal<bool> open(false);
  Fixture f(Column(
    {.align = Align::kStart}, Tooltip(Element(std::make_unique<Control>(&log, "child")), "tip"),
    Dialog({.open = open}, [] { return Tooltip(Button({.label = "Inside"}), "in the dialog"); })));
  REQUIRE(f.Rest(10, 10));
  open.set(true);
  const Frame frame = f.Paint();
  int surfaces = 0;
  for (const FrameItem& item : frame.items) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    surfaces += rect != nullptr && rect->fill == kLightTheme.surface ? 1 : 0;
  }
  CHECK(surfaces == 1);  // The panel.

  const auto button = std::ranges::find_if(frame.items, [](const FrameItem& item) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    return rect != nullptr && rect->fill == kLightTheme.button;
  });
  REQUIRE(button != frame.items.end());
  const Rect inside = std::get<RoundedRect>(*button).rect;
  f.Move(inside.x + 5, inside.y + 5);
  f.Paint();
  f.Wait(500);
  int with_tip = 0;
  for (const FrameItem& item : f.Paint().items) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    with_tip += rect != nullptr && rect->fill == kLightTheme.surface ? 1 : 0;
  }
  CHECK(with_tip == 2);
}

}  // namespace
}  // namespace mimikit
