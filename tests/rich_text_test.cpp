#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

using Parts = std::vector<TextPart>;

constexpr Color kBlue{.blue = 1};

std::vector<Color> ColorsOf(const std::vector<GlyphRun>& runs) {
  std::vector<Color> colors(runs.size());
  std::ranges::transform(runs, colors.begin(), &GlyphRun::color);
  return colors;
}

TEST_CASE("the parts of a rich text have their own font, size and color") {
  TestWindow window(Column({}, RichText(Parts{{.text = "one "},
                                              {.text = "two", .size = 28, .weight = 700},
                                              {.text = " three", .color = kRed}},
                                        {.text = {.color = kBlue}})));
  const std::vector<GlyphRun> runs = Runs(window.Paint());
  REQUIRE(runs.size() == 3);
  CHECK(ColorsOf(runs) == std::vector{kBlue, kBlue, kRed});
  CHECK(runs[0].size == style::kTextSize);
  CHECK(runs[1].size == 28);
  CHECK(runs[1].font != runs[0].font);
  CHECK(runs[2].font == runs[0].font);
  CHECK(runs[0].origin.y == runs[1].origin.y);
  CHECK(window.host.errors.empty());
}

TEST_CASE("a color does not move the letters") {
  TestWindow plain(Column({}, Text("AVAVA")));
  TestWindow colored(Column({}, RichText(Parts{{.text = "AV"}, {.text = "AVA", .color = kRed}})));
  const std::vector<GlyphRun> whole = Runs(plain.Paint());
  const std::vector<GlyphRun> parts = Runs(colored.Paint());
  REQUIRE(whole.size() == 1);
  REQUIRE(parts.size() == 2);
  std::vector<Glyph> joined = parts[0].glyphs;
  joined.insert(joined.end(), parts[1].glyphs.begin(), parts[1].glyphs.end());
  CHECK(joined == whole[0].glyphs);
  CHECK(parts[1].origin == whole[0].origin);
}

TEST_CASE("a mark that starts a part stays with its letter") {
  TestWindow window(
    Column({}, RichText(Parts{{.text = "Tie"},
                              {.text = "\u0302\u0301ng", .color = kRed, .underline = true}})));
  const std::vector<Rect> lines = Filled(window.Paint(), kRed);
  REQUIRE(lines.size() == 1);
  CHECK(lines[0].x == doctest::Approx(Width("Ti\u1EBF")).epsilon(0.05));
}

TEST_CASE("lines and backgrounds follow a part over its lines without the spaces at the end") {
  TestWindow window(
    Column({}, RichText(Parts{{.text = "aa "},
                              {.text = "bb cc", .background = kBlue, .underline = true},
                              {.text = " dd", .color = kRed, .strikethrough = true}})));
  // Wraps after "bb ".
  const Frame frame = window.Paint(Width("aa bb c"), 100);
  const std::vector<Rect> backgrounds = Filled(frame, kBlue);
  REQUIRE(backgrounds.size() == 2);
  CHECK(backgrounds[0].x == doctest::Approx(Width("aa bb") - Width("bb")).epsilon(0.05));
  CHECK(backgrounds[0].width == doctest::Approx(Width("bb")).epsilon(0.1));
  CHECK(backgrounds[1].x == 0);
  CHECK(backgrounds[1].y >= backgrounds[0].y + backgrounds[0].height);
  // The underline has the color of the letters, and the other line that of its part.
  const std::vector<Rect> under = Underlines(frame);
  REQUIRE(under.size() == 2);
  CHECK(under[0].height == 1);
  CHECK(under[0].x == backgrounds[0].x);
  const std::vector<Rect> across = Filled(frame, kRed);
  REQUIRE(across.size() == 1);
  CHECK(across[0].y < under[1].y);
}

TEST_CASE("backgrounds and the selection are as high as the lines are told to be") {
  TestWindow window(
    Column({}, RichText(Parts{{.text = "one\ntwo", .background = kRed}},
                        {.text = {.line_height = LineHeight::Pixels(40), .selectable = true}})));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 1, 5);
  Send(window, PointerAction::kMove, 199, 75);
  Release(window, 199, 75);
  const Frame frame = window.Paint();
  const std::vector<Rect> backgrounds = Filled(frame, kRed);
  const std::vector<Rect> selected = Filled(frame, kLightTheme.selection);
  REQUIRE(backgrounds.size() == 2);
  REQUIRE(selected.size() >= 2);
  CHECK(backgrounds[0].y == 0);
  CHECK(backgrounds[0].height == 40);
  CHECK(backgrounds[1].y == 40);
  CHECK(selected.front().height == 40);
  CHECK(selected.back().y == 40);
}

TEST_CASE("a change of nothing but colors lays out nothing") {
  const Signal<Parts> parts(Parts{{.text = "one"}, {.text = " two", .color = kRed}});
  auto probe = std::make_unique<Probe>(RichText(parts));
  const Probe* watched = probe.get();
  TestWindow window(Element(std::move(probe)));
  window.Paint();
  const int arranges = watched->arranges();
  REQUIRE(arranges > 0);
  const int invalidations = window.host.invalidations;

  parts.set(Parts{{.text = "one"}, {.text = " two", .color = kBlue, .underline = true}});
  CHECK(window.host.invalidations > invalidations);
  CHECK(ColorsOf(Runs(window.Paint())).back() == kBlue);
  CHECK(watched->arranges() == arranges);

  parts.set(Parts{{.text = "one"}, {.text = " two", .size = 30}});
  CHECK(Runs(window.Paint()).back().size == 30);
  CHECK(watched->arranges() > arranges);
}

TEST_CASE("a selection goes over the parts and stays when only their looks change") {
  const Signal<Parts> parts(Parts{{.text = "a\tb"},
                                  {.text = "\x01"
                                           "cd",
                                   .color = kRed}});
  TestWindow window(Column({}, RichText(parts, {.text = {.selectable = true}})));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, Width("a b") - Width("b"), LineHeight() / 2);
  Send(window, PointerAction::kMove, Width("a bc"), LineHeight() / 2);
  Release(window, Width("a bc"), LineHeight() / 2);
  // Without the control character, by which the offsets of the parts are shorter too.
  CHECK(window.host.primary == "bc");
  const std::vector<GlyphRun> runs = Runs(window.Paint());
  REQUIRE(runs.size() == 2);
  CHECK(runs[1].glyphs.size() == 2);

  parts.set(Parts{{.text = "a b"}, {.text = "cd", .weight = 700}});
  CHECK(Filled(window.Paint(), kLightTheme.selection).size() == 1);
  parts.set(Parts{{.text = "other"}});
  CHECK(Filled(window.Paint(), kLightTheme.selection).empty());
}

TEST_CASE("a rich text without letters is as high as a line") {
  for (const Parts& parts : {Parts{}, Parts{{.text = "", .size = 40}}}) {
    Probed probed(RichText(parts));
    TestWindow window(Column({}, std::move(probed.element)));
    CHECK(Runs(window.Paint()).empty());
    CHECK(probed.probe->bounds().height == doctest::Approx(LineHeight()));
  }
}

TEST_CASE("the ellipsis has the color of the letter before it") {
  TestWindow window(
    Column({}, RichText(Parts{{.text = "a "}, {.text = "long red text", .color = kRed}},
                        {.text = {.max_lines = 1}})));
  const std::vector<GlyphRun> runs = Runs(window.Paint(Width("a long r"), 40));
  REQUIRE(runs.size() == 3);
  CHECK(ColorsOf(runs)[1] == kRed);
  CHECK(ColorsOf(runs)[2] == kRed);
}

// A window with the focus that shows "go one or two" with two links, and what they were opened
// with.
struct Linked {
  explicit Linked(bool selectable = false)
      : parts(Parts{{.text = "go "},
                    {.text = "o", .link = "first"},
                    {.text = "ne", .weight = 700, .link = "first"},
                    {.text = " or "},
                    {.text = "two", .link = "second"}}) {
    window.emplace(Column(
      {},
      RichText(parts, {.text = {.selectable = selectable},
                       .on_link = [this](const std::string& link) { opened.push_back(link); }}),
      Button({.label = "after"})));
    window->root.OnFocusChange(true);
    Paint();
  }

  Frame Paint() { return window->Paint(300, 100); }
  // Clicks in the middle of the first line, `x` from the left.
  void Click(float x) {
    Press(*window, x, LineHeight() / 2);
    Release(*window, x, LineHeight() / 2);
  }
  // Where the focus ring is, from the left.
  std::vector<float> Rings() {
    std::vector<float> rings;
    for (const FrameItem& item : Paint().items) {
      const auto* rect = std::get_if<RoundedRect>(&item);
      if (rect != nullptr && rect->border_width > 0 && rect->border_color == kLightTheme.ring &&
          rect->rect.y < LineHeight() / 2) {
        rings.push_back(rect->rect.x);
      }
    }
    return rings;
  }

  Signal<Parts> parts;
  std::vector<std::string> opened;
  std::optional<TestWindow> window;
};

// Where the two links are.
const float kFirst = 24;
float Second() { return Width("go one or t"); }

TEST_CASE("a click on a link tells the app, and one beside it does not") {
  for (const bool selectable : {false, true}) {
    CAPTURE(selectable);
    Linked linked(selectable);
    linked.Click(4);
    linked.Click(280);
    CHECK(linked.opened.empty());
    linked.Click(kFirst);
    linked.Click(Second() + 4);
    CHECK(linked.opened == std::vector<std::string>{"first", "second"});
    CHECK(linked.window->host.cursors.back() == CursorShape::kPointer);
    // Let go beside it.
    Press(*linked.window, kFirst, LineHeight() / 2);
    Release(*linked.window, 4, LineHeight() / 2);
    CHECK(linked.opened.size() == 2);
  }
}

TEST_CASE("a drag over a link selects it instead of opening it") {
  Linked linked(true);
  Press(*linked.window, Width("go"), LineHeight() / 2);
  Send(*linked.window, PointerAction::kMove, kFirst + 8, LineHeight() / 2);
  Release(*linked.window, kFirst + 8, LineHeight() / 2);
  Press(*linked.window, kFirst, LineHeight() / 2);
  Send(*linked.window, PointerAction::kMove, kFirst + 8, LineHeight() / 2);
  Release(*linked.window, kFirst + 8, LineHeight() / 2);
  CHECK(linked.opened.empty());
  CHECK(!linked.window->host.primary.empty());
}

TEST_CASE("Tab stops at each link, and Enter opens it") {
  for (const bool selectable : {false, true}) {
    CAPTURE(selectable);
    Linked linked(selectable);
    TestWindow& window = *linked.window;
    Down(window, Key::kEnter);
    CHECK(linked.opened.empty());
    Down(window, Key::kTab);
    const std::vector<float> first = linked.Rings();
    // One link of two weights, on one line.
    REQUIRE(first.size() == 1);
    Down(window, Key::kEnter);
    Down(window, Key::kTab);
    REQUIRE(linked.Rings().size() == 1);
    CHECK(linked.Rings()[0] > first[0]);
    Down(window, Key::kEnter);
    CHECK(linked.opened == std::vector<std::string>{"first", "second"});
    // The button, and back to the last link.
    Down(window, Key::kTab);
    CHECK(linked.Rings().empty());
    Down(window, Key::kTab, {.shift = true});
    Down(window, Key::kEnter);
    CHECK(linked.opened.back() == "second");
    Down(window, Key::kTab, {.shift = true});
    CHECK(linked.Rings() == first);
    // Around the ends of the window.
    Down(window, Key::kTab, {.shift = true});
    CHECK(linked.Rings().empty());
    Down(window, Key::kTab);
    CHECK(linked.Rings() == first);
  }
}

TEST_CASE("Tab goes on from where a press left the text") {
  Linked linked(true);
  linked.Click(Width("go one o"));
  Down(*linked.window, Key::kTab);
  Down(*linked.window, Key::kEnter);
  CHECK(linked.opened == std::vector<std::string>{"second"});
  linked.Click(Width("go one o"));
  Down(*linked.window, Key::kTab, {.shift = true});
  Down(*linked.window, Key::kEnter);
  CHECK(linked.opened.back() == "first");
}

TEST_CASE("a link that changes loses the focus of the keyboard, and one that stays keeps it") {
  Linked linked;
  Down(*linked.window, Key::kTab);
  REQUIRE(linked.Rings().size() == 1);
  Parts parts = linked.parts.get();
  parts.back().link = "third";
  linked.parts.set(parts);
  CHECK(linked.Rings().size() == 1);
  parts[1].link = parts[2].link = "other";
  linked.parts.set(parts);
  CHECK(linked.Rings().empty());
  linked.parts.set(Parts{{.text = "no links"}});
  linked.Paint();
  Down(*linked.window, Key::kEnter);
  CHECK(linked.opened.empty());
}

TEST_CASE("a link behind a text that changes keeps the focus and the press") {
  const Signal<int> left(12);
  std::vector<std::string> opened;
  TestWindow window(RichText(
    [left] {
      return Parts{{.text = std::to_string(left.get()) + " left "},
                   {.text = "cancel", .link = "x"}};
    },
    {.on_link = [&](const std::string& link) { opened.push_back(link); }}));
  window.root.OnFocusChange(true);
  window.Paint(200, 100);
  Down(window, Key::kTab);
  left.set(9);
  window.Paint(200, 100);
  Down(window, Key::kEnter);
  CHECK(opened.size() == 1);
  // Also where no frame has come in between.
  const float x = Width("9 left can");
  Press(window, x, LineHeight() / 2);
  left.set(8);
  window.Paint(200, 100);
  left.set(7);
  Release(window, x, LineHeight() / 2);
  CHECK(opened.size() == 2);
}

TEST_CASE("a press on a link that is gone, but still seen, opens no other") {
  const Signal<Parts> parts(Parts{
    {.text = "keep", .link = "keep"}, {.text = " or "}, {.text = "delete", .link = "delete"}});
  std::vector<std::string> opened;
  TestWindow window(
    RichText(parts, {.on_link = [&](const std::string& link) { opened.push_back(link); }}));
  window.Paint(200, 100);
  parts.set(
    {{.text = "delete", .link = "delete"}, {.text = " or "}, {.text = "keep", .link = "keep"}});
  Press(window, 4, LineHeight() / 2);
  Release(window, 4, LineHeight() / 2);
  CHECK(opened.empty());
  window.Paint(200, 100);
  Press(window, 4, LineHeight() / 2);
  Release(window, 4, LineHeight() / 2);
  CHECK(opened == std::vector<std::string>{"delete"});
}

TEST_CASE("Tab passes over links that a limit of lines hides") {
  std::vector<std::string> opened;
  const auto open = [&](const std::string& link) { opened.push_back(link); };
  const Parts parts{{.text = "a", .link = "first"},
                    {.text = " very long text that does not fit in there "},
                    {.text = "b", .link = "second"}};
  TestWindow window(
    Column({}, RichText(parts, {.text = {.max_lines = 1}, .on_link = open}),
           Button({.label = "after", .on_click = [&] { opened.emplace_back("after"); }})));
  window.root.OnFocusChange(true);
  window.Paint(80, 100);
  for (int i = 0; i < 2; ++i) {
    Down(window, Key::kTab);
    Down(window, Key::kEnter);
  }
  CHECK(opened == std::vector<std::string>{"first", "after"});
  Down(window, Key::kTab, {.shift = true});
  Down(window, Key::kEnter);
  CHECK(opened.back() == "first");
  // With room it is there, and it loses the focus with that.
  window.Paint(800, 100);
  Down(window, Key::kTab);
  Down(window, Key::kEnter);
  CHECK(opened.back() == "second");
  window.Paint(80, 100);
  const size_t count = opened.size();
  Down(window, Key::kEnter);
  CHECK(opened.size() == count);
}

TEST_CASE("Tab passes over links that an ellipsis hides before the last line") {
  std::vector<std::string> opened;
  const Parts parts{{.text = "seen", .link = "first"},
                    {.text = " very long text that does not fit in there "},
                    {.text = "b", .link = "hidden"},
                    {.text = "\n"},
                    {.text = "c", .link = "last"}};
  Element element =
    RichText(parts, {.text = {.max_lines = 5, .wrap = TextWrap::kNone},
                     .on_link = [&](const std::string& link) { opened.push_back(link); }});
  std::unique_ptr<Widget> widget = std::move(element).Take();
  const WidgetText* const text = widget->accessible_text();
  TestWindow window(Column({}, Element(std::move(widget))));
  window.root.OnFocusChange(true);
  window.Paint(100, 100);
  for (int i = 0; i < 2; ++i) {
    Down(window, Key::kTab);
    Down(window, Key::kEnter);
  }
  Down(window, Key::kTab, {.shift = true});
  Down(window, Key::kEnter);
  CHECK(opened == std::vector<std::string>{"first", "last", "first"});

  // The same letters have no line, for a screen reader.
  const size_t newline = text->text().find('\n');
  CHECK(text->GetLine(0).begin == 0);
  CHECK(text->GetLine(0).end < newline);
  CHECK(text->GetLine(newline - 1) == TextRange{});
  CHECK(text->GetLine(newline) == TextRange{});
  CHECK(text->GetLine(newline + 1) == TextRange{.begin = newline + 1, .end = newline + 2});
}

TEST_CASE("a line goes up to the next one, whatever breaks it") {
  for (const std::string line_break : {"\n", "\r\n", "\r", "\u2028"}) {
    const std::string text = "ab" + line_break + "cd";
    std::unique_ptr<Widget> widget = Text(text).Take();
    const WidgetText* const shown = widget->accessible_text();
    TestWindow window(Column({}, Element(std::move(widget))));
    window.Paint();
    const size_t next = text.size() - 2;
    for (size_t offset = 0; offset < text.size(); ++offset) {
      CHECK(
        shown->GetLine(offset) ==
        (offset < next ? TextRange{.end = next} : TextRange{.begin = next, .end = text.size()}));
    }
  }
}

TEST_CASE("selecting takes the keys from a link that was pressed") {
  Linked linked(true);
  TestWindow& window = *linked.window;
  Press(window, kFirst, LineHeight() / 2);
  Send(window, PointerAction::kMove, Second() + 4, LineHeight() / 2);
  Release(window, Second() + 4, LineHeight() / 2);
  Down(window, Key::kEnter);
  CHECK(linked.opened.empty());
  linked.Click(kFirst);
  CHECK(linked.opened.size() == 1);
  Down(window, Key::kRight, {.shift = true});
  Down(window, Key::kEnter);
  CHECK(linked.opened.size() == 1);
}

TEST_CASE("a window that gets the focus back does not go to a link that selecting has left") {
  Linked linked(true);
  TestWindow& window = *linked.window;
  Down(window, Key::kTab);
  Down(window, Key::kTab);
  Down(window, Key::kRight, {.shift = true});
  window.root.OnFocusChange(false);
  window.root.OnFocusChange(true);
  Down(window, Key::kEnter);
  CHECK(linked.opened.empty());
}

TEST_CASE("a line break of two characters in two parts is one") {
  for (const bool selectable : {false, true}) {
    CAPTURE(selectable);
    TestWindow window(Column({},
                             RichText(Parts{{.text = "a\r"}, {.text = ""}, {.text = "\nb"}},
                                      {.text = {.selectable = selectable}}),
                             Button({.label = "after"})));
    window.Paint(200, 200);
    CHECK(window.root.GetAccessibleTree().nodes[1].bounds.height ==
          doctest::Approx(2 * LineHeight()).epsilon(0.05));
  }
}

TEST_CASE("links look like links, and like other text without a handler") {
  const Parts parts{{.text = "a "}, {.text = "link", .link = "x"}, {.text = " b", .link = "y"}};
  TestWindow with(Column({}, RichText(parts, {.on_link = [](const std::string&) {}})));
  Frame frame = with.Paint();
  CHECK(ColorsOf(Runs(frame)).back() == kLightTheme.link);
  CHECK(Filled(frame, kLightTheme.link).size() == 2);
  TestWindow without(Column({}, RichText(parts)));
  frame = without.Paint();
  CHECK(Runs(frame).size() == 1);
  CHECK(Filled(frame, kLightTheme.link).empty());
  // The app may say otherwise.
  TestWindow bare(
    Column({}, RichText(Parts{{.text = "l", .color = kRed, .underline = false, .link = "x"}},
                        {.on_link = [](const std::string&) {}})));
  frame = bare.Paint();
  CHECK(ColorsOf(Runs(frame)) == std::vector{kRed});
  CHECK(Filled(frame, kRed).empty());
}

TEST_CASE("the context menu of a link copies it") {
  for (const bool selectable : {false, true}) {
    CAPTURE(selectable);
    Linked linked(selectable);
    TestWindow& window = *linked.window;
    // Beside the links, only a text that can be selected has a menu.
    Send(window, PointerAction::kPress, 4, LineHeight() / 2, PointerButton::kSecondary);
    CHECK(window.host.popups.size() == (selectable ? 1 : 0));
    if (selectable) {
      window.root.OnPopupClosed();
    }
    Send(window, PointerAction::kPress, kFirst, LineHeight() / 2, PointerButton::kSecondary);
    REQUIRE(window.host.popups.size() == (selectable ? 2 : 1));
    // Its first item.
    TestPopup& opened = window.host.popups.back();
    TestWindow menu(std::move(opened.content));
    menu.root.set_popup();
    menu.root.OnFocusChange(true);
    menu.Paint(opened.size.width, opened.size.height);
    Down(menu, Key::kDown);
    Down(menu, Key::kEnter);
    CHECK(window.host.clipboard == "first");
    CHECK(linked.opened.empty());
  }
}

TEST_CASE("a text with links leaves the presses beside them to its row") {
  const Signal<std::optional<int>> selected{std::optional<int>()};
  std::vector<std::string> opened;
  TestWindow window(ListView(
    std::vector<int>{0, 1}, [](int item) { return item; },
    [&opened](const Signal<int>& /*item*/) {
      return RichText(Parts{{.text = "go "}, {.text = "one", .link = "first"}},
                      {.on_link = [&opened](const std::string& link) { opened.push_back(link); }});
    },
    ListOptions<int, int>{.selected = selected}));
  window.Paint();
  Press(window, 4, 1.5F * LineHeight());
  Release(window, 4, 1.5F * LineHeight());
  CHECK(selected.get() == 1);
  CHECK(opened.empty());
  Press(window, kFirst, LineHeight() / 2);
  Release(window, kFirst, LineHeight() / 2);
  CHECK(opened == std::vector<std::string>{"first"});
  CHECK(selected.get() == 1);
}

}  // namespace
}  // namespace mimikit
