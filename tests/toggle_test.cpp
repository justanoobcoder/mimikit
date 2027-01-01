// Checkbox and Switch.

#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// The box or pill with the room for the focus ring around it.
constexpr float kRingSpace = style::kToggleRingGap + style::kRingWidth;
constexpr float kSlot = style::kCheckboxSize + (2 * kRingSpace);  // Of a checkbox.
constexpr float kSwitchSlot = style::kSwitchHeight + (2 * kRingSpace);
constexpr float kLabelX = kSlot + style::kToggleLabelGap;

enum class Kind : uint8_t { kCheckbox, kSwitch };
constexpr Kind kKinds[] = {Kind::kCheckbox, Kind::kSwitch};

Element Make(Kind kind, const Signal<bool>& value, Prop<std::string> label = {},
             Prop<bool> disabled = {false}) {
  if (kind == Kind::kCheckbox) {
    return Checkbox({.checked = value, .label = std::move(label), .disabled = std::move(disabled)});
  }
  return Switch({.on = value, .label = std::move(label), .disabled = std::move(disabled)});
}

// At the top left corner, as large as it wants to be.
Element Corner(Element element) { return Column({.align = Align::kStart}, std::move(element)); }

void Up(TestWindow& window, Key key) { window.root.OnKey({.key = key, .pressed = false}); }

std::vector<RoundedRect> Rects(const Frame& frame) {
  std::vector<RoundedRect> rects;
  for (const FrameItem& item : frame.items) {
    if (const auto* rect = std::get_if<RoundedRect>(&item)) {
      rects.push_back(*rect);
    }
  }
  return rects;
}

std::vector<Stroke> Strokes(const Frame& frame) {
  std::vector<Stroke> strokes;
  for (const FrameItem& item : frame.items) {
    if (const auto* stroke = std::get_if<Stroke>(&item)) {
      strokes.push_back(*stroke);
    }
  }
  return strokes;
}

// Focuses the first widget with Tab.
void Focus(TestWindow& window) {
  window.Paint();
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
}

TEST_CASE("a click on the box or the label of a toggle changes its signal") {
  for (const Kind kind : kKinds) {
    const Signal<bool> value(false);
    TestWindow window(Corner(Make(kind, value, "Label")));
    window.Paint();
    Press(window, 10, 10);
    CHECK_FALSE(value.Peek());
    Release(window, 10, 10);
    CHECK(value.Peek());
    const float label = kind == Kind::kCheckbox ? kLabelX + 5 : 50;
    Press(window, label, 10);
    Release(window, label, 10);
    CHECK_FALSE(value.Peek());
  }
}

TEST_CASE("a mixed checkbox shows a dash until the app ends that, and a click still changes it") {
  const Signal<bool> checked(false);
  const Signal<bool> mixed(true);
  TestWindow window(Corner(Checkbox({.checked = checked, .mixed = mixed})));
  const std::vector<Stroke> dash = Strokes(window.Paint());
  REQUIRE(dash.size() == 1);
  CHECK(dash[0].from.y == dash[0].to.y);
  Press(window, 10, 10);
  Release(window, 10, 10);
  CHECK(checked.Peek());
  CHECK(Strokes(window.Paint()).size() == 1);
  mixed.set(false);
  CHECK(Strokes(window.Paint()).size() == 2);  // The tick.
  checked.set(false);
  CHECK(Strokes(window.Paint()).empty());
}

TEST_CASE("a press on a toggle that leaves it does not change it") {
  for (const Kind kind : kKinds) {
    const Signal<bool> value(false);
    TestWindow window(Corner(Make(kind, value)));
    window.Paint();
    Press(window, 10, 10);
    Send(window, PointerAction::kMove, 150, 80);
    Release(window, 150, 80);
    CHECK_FALSE(value.Peek());
    Press(window, 10, 10);
    Send(window, PointerAction::kLeave, 10, 10);
    Release(window, 10, 10);
    CHECK_FALSE(value.Peek());
  }
}

TEST_CASE("Space changes a toggle when it comes up, once however long it was held") {
  for (const Kind kind : kKinds) {
    const Signal<bool> value(false);
    TestWindow window(Corner(Make(kind, value)));
    Focus(window);
    Down(window, Key::kSpace);
    for (int i = 0; i < 3; ++i) {
      window.root.OnKey({.key = Key::kSpace, .repeated = true});
    }
    CHECK_FALSE(value.Peek());
    Up(window, Key::kSpace);
    CHECK(value.Peek());
  }
}

TEST_CASE("Enter does not change a toggle and goes to its parent") {
  for (const Kind kind : kKinds) {
    const Signal<bool> value(false);
    Log log;
    auto parent = std::make_unique<Control>(&log, "parent");
    parent->can_focus = false;
    parent->Append(Make(kind, value).Take());
    TestWindow window{Element(std::move(parent))};
    Focus(window);
    log.clear();
    Down(window, Key::kEnter);
    CHECK_FALSE(value.Peek());
    CHECK(log == Log{"parent key"});
    Down(window, Key::kSpace);
    CHECK(log == Log{"parent key"});
  }
}

TEST_CASE("a disabled toggle ignores input, also while it is pressed") {
  for (const Kind kind : kKinds) {
    const Signal<bool> value(false);
    SUBCASE("constant") {
      TestWindow window(Corner(Make(kind, value, {}, true)));
      Focus(window);
      Down(window, Key::kSpace);
      Up(window, Key::kSpace);
      Press(window, 10, 10);
      Release(window, 10, 10);
      CHECK_FALSE(value.Peek());
    }
    SUBCASE("by a signal") {
      const Signal<bool> disabled(false);
      TestWindow window(Corner(Make(kind, value, {}, disabled)));
      Focus(window);
      Down(window, Key::kSpace);
      Press(window, 10, 10);
      disabled.set(true);
      Release(window, 10, 10);
      Up(window, Key::kSpace);
      disabled.set(false);
      Release(window, 10, 10);
      CHECK_FALSE(value.Peek());
    }
  }
}

TEST_CASE("a toggle follows its signal without a layout") {
  for (const Kind kind : kKinds) {
    const Signal<bool> value(false);
    Probed box(10, 10);
    Probe* const probe = box.probe;
    TestWindow window(Column({}, Make(kind, value, "Label"), std::move(box.element)));
    const Frame off = window.Paint();
    const int measures = probe->measures();
    const int arranges = probe->arranges();
    const int matches = window.fonts.matches;

    window.host.invalidations = 0;
    value.set(true);
    CHECK(window.host.invalidations == 1);
    // A switch slides there.
    window.host.now += std::chrono::seconds(1);
    const Frame on = window.Paint();
    CHECK(Rects(off)[0].fill == kLightTheme.field);
    CHECK(Rects(on)[0].fill == kLightTheme.accent);
    CHECK(probe->measures() == measures);
    CHECK(probe->arranges() == arranges);
    CHECK(window.fonts.matches == matches);
  }
}

TEST_CASE("the knob of a switch moves, and stays in the middle at any scale") {
  for (const float scale : {1.0F, 1.25F, 1.5F}) {
    const Signal<bool> value(false);
    TestWindow window(Column({.padding = 3}, Switch({.on = value})));
    for (const bool on : {false, true}) {
      value.set(on);
      window.host.now += std::chrono::seconds(1);
      const std::vector<RoundedRect> rects = Rects(window.Paint(200, 100, scale));
      REQUIRE(rects.size() >= 2);
      const Rect pill = rects[0].rect;
      const Rect knob = rects[1].rect;
      CHECK(knob.width == doctest::Approx(knob.height));
      CHECK(knob.y - pill.y == doctest::Approx(pill.y + pill.height - knob.y - knob.height));
      const float left = knob.x - pill.x;
      const float right = pill.x + pill.width - knob.x - knob.width;
      CHECK((on ? right : left) == doctest::Approx(knob.y - pill.y));
      CHECK((on ? left : right) > knob.y - pill.y);
    }
  }
}

TEST_CASE("the box of a checkbox is on whole pixels and the tick follows it") {
  const Signal<bool> value(true);
  TestWindow window(Column({.padding = 3}, Checkbox({.checked = value})));
  const Frame frame = window.Paint(200, 100, 1.25F);
  const Rect box = Rects(frame)[0].rect;
  for (const float edge : {box.x, box.y, box.x + box.width, box.y + box.height}) {
    CHECK(edge * 1.25F == doctest::Approx(std::round(edge * 1.25F)));
  }
  const std::vector<Stroke> strokes = Strokes(frame);
  REQUIRE(strokes.size() == 2);
  CHECK(strokes[0].to.x == strokes[1].from.x);
  CHECK(strokes[0].to.y == strokes[1].from.y);
  CHECK((strokes[0].from.x - box.x) / box.width == doctest::Approx(0.22F));
  CHECK((strokes[1].to.y - box.y) / box.height == doctest::Approx(0.32F));
}

TEST_CASE("the label of a toggle is beside it, with the box on its first line") {
  const std::string text = "A label that is long enough to wrap";
  const Size one_line = TextSize("Ok");
  for (const Kind kind : kKinds) {
    const float width =
      kind == Kind::kCheckbox ? style::kCheckboxSize : static_cast<float>(style::kSwitchWidth);
    const float slot_width = width + (2 * kRingSpace);
    const float slot_height = kind == Kind::kCheckbox ? kSlot : kSwitchSlot;
    const float label_x = slot_width + style::kToggleLabelGap;
    Shaper shaper(TestFonts());
    LayoutContext context{.shaper = shaper};
    const Signal<bool> value(false);
    const Signal<std::string> label{std::string()};
    const std::unique_ptr<Widget> widget = Make(kind, value, label).Take();
    CHECK(widget->Measure({}, context) == Size{.width = slot_width, .height = slot_height});
    label.set("Ok");
    CHECK(widget->Measure({}, context) ==
          Size{.width = label_x + one_line.width, .height = slot_height});
    label.set(text);
    const Size wrapped = widget->Measure({.max = {.width = 130, .height = kUnbounded}}, context);
    CHECK(wrapped.width <= 130);
    CHECK(wrapped.height > slot_height);

    for (const std::string& shown : {std::string("Ok"), text}) {
      std::unique_ptr<Widget> shown_widget = Make(kind, value, shown).Take();
      const Widget& child = *shown_widget->children()[0];
      TestWindow window{Element(std::move(shown_widget))};
      const Frame frame = window.Paint(130, 200);
      const Rect box = Rects(frame)[0].rect;
      CHECK(child.bounds().x == label_x);
      CHECK(std::abs((child.bounds().y + (one_line.height / 2)) - (box.y + (box.height / 2))) <= 1);
    }
  }
}

TEST_CASE("the label of a checkbox can be a text that is struck out while it is checked") {
  const Signal<bool> done(false);
  const Signal<bool> disabled(false);
  TestWindow window(Corner(Checkbox({.checked = done, .disabled = disabled}, RichText([done] {
                                      TextPart part{.text = "Milk"};
                                      if (done.get()) {
                                        part.color = ThemeColor::kSecondaryText;
                                        part.strikethrough = true;
                                      }
                                      return std::vector<TextPart>{part};
                                    }))));
  const Frame off = window.Paint();
  CHECK(Rects(off).size() == 1);  // Only the box.
  CHECK(Runs(off).at(0).color == kLightTheme.text);
  Press(window, kLabelX + 5, 10);
  Release(window, kLabelX + 5, 10);
  CHECK(done.Peek());
  const Frame on = window.Paint();
  REQUIRE(Rects(on).size() == 2);
  const RoundedRect line = Rects(on)[1];
  CHECK(line.rect.x == doctest::Approx(kLabelX));
  CHECK(std::abs(line.rect.width - TextSize("Milk").width) <= 0.5F);
  CHECK(line.fill == kLightTheme.secondary_text);
  CHECK(Runs(on).at(0).color == kLightTheme.secondary_text);

  done.set(false);
  disabled.set(true);
  CHECK(Runs(window.Paint()).at(0).color == kLightTheme.disabled_text);
}

TEST_CASE("the box of a checkbox is in the middle of a label without lines") {
  for (const float height : {10.0F, 80.0F}) {
    Probed label(30, height);
    const Probe* const probe = label.probe;
    TestWindow window(Corner(Checkbox({}, std::move(label.element))));
    const Rect box = Rects(window.Paint(200, 100))[0].rect;
    const Rect content = probe->bounds();
    CHECK(content.height == height);
    CHECK(content.y >= 0);
    CHECK(std::abs(content.y + (height / 2) - (box.y + (box.height / 2))) <= 0.5F);
  }
}

TEST_CASE("a toggle stretched in height stays in the middle") {
  const Signal<bool> value(false);
  TestWindow window(Checkbox({.checked = value}));
  const Rect box = Rects(window.Paint(200, 100))[0].rect;
  CHECK(box.y + (box.height / 2) == 50);
  CHECK(box.x == kRingSpace);
}

TEST_CASE("the focus ring goes around the box, apart from it") {
  for (const Kind kind : kKinds) {
    const Signal<bool> value(true);
    TestWindow window(Corner(Make(kind, value)));
    Focus(window);
    const std::vector<RoundedRect> rects = Rects(window.Paint());
    const RoundedRect& ring = rects.back();
    CHECK(ring.border_color == kLightTheme.ring);
    CHECK(ring.fill.alpha == 0);
    CHECK(ring.rect.x == 0);
    CHECK(ring.rect.y == 0);
    CHECK(rects[0].rect.x - ring.border_width > ring.rect.x);
    CHECK(ring.rect.height == (kind == Kind::kCheckbox ? kSlot : kSwitchSlot));
  }
}

// What a toggle paints, apart from where.
std::vector<Color> Colors(const Frame& frame) {
  std::vector<Color> colors;
  for (const RoundedRect& rect : Rects(frame)) {
    colors.push_back(rect.fill);
  }
  for (const Stroke& stroke : Strokes(frame)) {
    colors.push_back(stroke.color);
  }
  for (const GlyphRun& run : Runs(frame)) {
    colors.push_back(run.color);
  }
  return colors;
}

TEST_CASE("a disabled toggle looks disabled, on and off, in both themes") {
  for (const Theme& theme : {kLightTheme, kDarkTheme}) {
    for (const Kind kind : kKinds) {
      for (const bool on : {false, true}) {
        const Signal<bool> value(on);
        const Signal<bool> disabled(false);
        TestWindow window(Corner(Make(kind, value, "a", disabled)));
        window.root.set_theme(theme);
        const std::vector<Color> enabled = Colors(window.Paint());
        CHECK(enabled.back() == theme.text);
        CHECK(enabled.front() == (on ? theme.accent : theme.field));
        disabled.set(true);
        const std::vector<Color> greyed = Colors(window.Paint());
        CHECK(greyed.back() == theme.disabled_text);
        CHECK(greyed.front() == (on ? theme.disabled_text : theme.button_disabled));
      }
    }
  }
}

// Where the knob of a switch at the top left corner is: 6 when off, 26 when on.
float KnobX(const Frame& frame) {
  for (const RoundedRect& rect : Rects(frame)) {
    if (rect.rect.width == 16) {
      return rect.rect.x;
    }
  }
  return -1;
}

using std::chrono::milliseconds;

TEST_CASE("the knob of a switch slides over, and then no frame is asked for") {
  const Signal<bool> value(false);
  TestWindow window(Corner(Switch({.on = value})));
  window.host.now += std::chrono::seconds(1);
  CHECK(KnobX(window.Paint()) == 6);
  value.set(true);
  window.host.invalidations = 0;
  CHECK(KnobX(window.Paint()) == 6);
  CHECK(window.host.invalidations == 1);
  window.host.now += milliseconds(60);
  const Frame half = window.Paint();
  // More than half of the way, as it slows down.
  CHECK(KnobX(half) > 16);
  CHECK(KnobX(half) < 26);
  // Off below, and on fading in over it.
  CHECK(Rects(half)[0].fill == kLightTheme.field);
  CHECK(Rects(half)[1].fill.alpha < 1);
  CHECK(Rects(half)[1].fill.alpha > 0.5F);
  window.host.now += milliseconds(60);
  window.host.invalidations = 0;
  const Frame end = window.Paint();
  CHECK(KnobX(end) == 26);
  CHECK(Rects(end)[0].fill == kLightTheme.accent);
  CHECK(window.host.invalidations == 0);
  CHECK(window.host.wakeups.empty());
}

TEST_CASE("a switch shows its value at once when first painted, or painted long after a change") {
  const Signal<bool> value(false);
  TestWindow window(Corner(Switch({.on = value})));
  value.set(true);
  window.host.invalidations = 0;
  CHECK(KnobX(window.Paint()) == 26);
  CHECK(window.host.invalidations == 0);
  value.set(false);
  window.host.now += std::chrono::seconds(5);
  window.host.invalidations = 0;
  CHECK(KnobX(window.Paint()) == 6);
  CHECK(window.host.invalidations == 0);
}

TEST_CASE("a switch turned back on its way goes from where it is, and takes input meanwhile") {
  const Signal<bool> value(false);
  TestWindow window(Corner(Switch({.on = value})));
  Focus(window);
  Press(window, 10, 10);
  Release(window, 10, 10);
  CHECK(value.Peek());
  window.host.now += milliseconds(40);
  const float there = KnobX(window.Paint());
  CHECK(there > 6);
  CHECK(there < 26);
  Down(window, Key::kSpace);
  Up(window, Key::kSpace);
  CHECK_FALSE(value.Peek());
  CHECK(KnobX(window.Paint()) == doctest::Approx(there));
  window.host.now += milliseconds(120);
  CHECK(KnobX(window.Paint()) == 6);
}

}  // namespace
}  // namespace mimikit
