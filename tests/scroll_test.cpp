#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <numeric>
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
#include "ui/painter.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

constexpr Themes kLight{.window = kLightTheme};

// Gives its child a height, whatever the parent offers.
class Fixed : public Widget {
 public:
  Fixed(float height, Element child) : Widget(Role::kGroup), height_(height) {
    Append(std::move(child).Take());
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    children()[0]->Measure({.max = {.width = constraints.max.width, .height = height_}}, context);
    return {.width = 50, .height = height_};
  }

  void OnArrange(LayoutContext& context) override {
    children()[0]->Arrange(
      {.x = bounds().x, .y = bounds().y, .width = bounds().width, .height = height_}, context);
  }

 private:
  float height_;
};

// Takes the pointer itself, and records where its events were.
class Recorder : public Fixed {
 public:
  using Fixed::Fixed;

  Widget* HitTest(Point point) override { return Contains(bounds(), point) ? this : nullptr; }
  void OnPointer(const PointerEvent& event) override { positions.push_back(event.position); }

  std::vector<Point> positions;
};

Element WithHeight(float height, Element child) {
  return Element(std::make_unique<Fixed>(height, std::move(child)));
}

// A Scroll for a tree that is being built, and a pointer to look at it later.
struct View {
  explicit View(Element child) : View(Scroll(std::move(child)).Take()) {}
  explicit View(std::unique_ptr<Widget> made) : widget(made.get()), element(std::move(made)) {}

  float offset() const { return widget->scroll_offset().y; }

  Widget* widget;
  Element element;
};

// `count` boxes of 50 by `height` below each other.
Element Boxes(int count, float height = 30, std::vector<Probe*>* probes = nullptr) {
  std::vector<Element> list;
  for (int i = 0; i < count; ++i) {
    Probed box(50, height);
    if (probes != nullptr) {
      probes->push_back(box.probe);
    }
    list.push_back(std::move(box.element));
  }
  return Column({.align = Align::kStart}, std::move(list));
}

void Wheel(TestWindow& window, float delta, float y = 10, float x = 10) {
  window.root.OnScroll({.position = {.x = x, .y = y}, .delta = {.y = delta}});
}
std::vector<RoundedRect> Rects(const Frame& frame) {
  std::vector<RoundedRect> rects;
  for (const FrameItem& item : frame.items) {
    if (const auto* rect = std::get_if<RoundedRect>(&item)) {
      rects.push_back(*rect);
    }
  }
  return rects;
}

bool HasIndicator(const RoundedRect& rect) { return rect.fill == kLightTheme.scrollbar; }
bool HasRing(const RoundedRect& rect) { return rect.border_color == kLightTheme.ring; }

// Buttons "0", "1", ... in a column without gaps.
Element Buttons(int count, std::string& clicked) {
  std::vector<Element> list;
  for (int i = 0; i < count; ++i) {
    const std::string name = std::to_string(i);
    list.push_back(Button({.label = name, .on_click = [&clicked, name] { clicked += name; }}));
  }
  return Column({}, std::move(list));
}

float ButtonHeight() { return TextSize("0").height + (2 * style::kButtonPaddingY); }

TEST_CASE("the wheel scrolls and stops at both ends") {
  View view(Boxes(10));
  TestWindow window(std::move(view.element));
  window.Paint();
  Wheel(window, -10);
  CHECK(view.offset() == 0);
  Wheel(window, 48);
  CHECK(view.offset() == 48);
  CHECK(window.host.invalidations == 1);
  CHECK(Rects(window.Paint()).at(0).rect.y == 30 - 48);
  Wheel(window, 1000);
  CHECK(view.offset() == 200);
  window.Paint();
  window.host.invalidations = 0;
  Wheel(window, 1);
  window.root.OnScroll({.position = {.x = 10, .y = 10}, .delta = {.x = -48}});
  CHECK(view.offset() == 200);
  CHECK(window.host.invalidations == 0);
}

TEST_CASE("the offset follows content that shrinks and a window that grows") {
  const Signal<std::string> text("1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12");
  View view{Text(text)};
  TestWindow window(std::move(view.element));
  window.Paint();
  const float height = TextSize(text.get()).height;
  REQUIRE(height > 150);
  Wheel(window, 1000);
  CHECK(view.offset() == height - 100);
  window.Paint(200, 150);
  CHECK(view.offset() == height - 150);
  window.Paint(200, 100);
  CHECK(view.offset() == height - 150);
  text.set("1\n2");
  window.Paint();
  CHECK(view.offset() == 0);
}

TEST_CASE("in a Column a growing Scroll gets the space that is left") {
  View view(Boxes(10));
  TestWindow window(Column({}, Probed(10, 40).element, Grow(std::move(view.element))));
  window.Paint();
  CHECK(view.widget->bounds() == Rect{.y = 40, .width = 200, .height = 60});
  Wheel(window, 1000, 50);
  CHECK(view.offset() == 240);
}

TEST_CASE("an inner Scroll scrolls first, and the outer one when it is at its end") {
  View inner(Boxes(5));
  Widget* const inner_widget = inner.widget;
  View outer(Column({}, WithHeight(60, std::move(inner.element)), Probed(10, 200).element));
  TestWindow window(std::move(outer.element));
  window.Paint();
  const auto inner_offset = [inner_widget] { return inner_widget->scroll_offset().y; };
  Wheel(window, 80);
  CHECK(inner_offset() == 80);
  Wheel(window, 48);
  CHECK(inner_offset() == 90);
  CHECK(outer.offset() == 0);
  Wheel(window, 48);
  CHECK(outer.offset() == 48);
  // The inner one has moved up, and only 12 pixels of it are left in view.
  Wheel(window, -20);
  CHECK(inner_offset() == 70);
  Wheel(window, -20, 40);
  CHECK(outer.offset() == 28);
  CHECK(inner_offset() == 70);
}

TEST_CASE("the wheel over a widget in a Scroll scrolls it") {
  std::string clicked;
  View view(Buttons(20, clicked));
  TestWindow window(std::move(view.element));
  window.Paint();
  Wheel(window, 30);
  CHECK(view.offset() == 30);
}

TEST_CASE("scrolling lays nothing out") {
  std::vector<Probe*> rows;
  View view(Boxes(1000, 20, &rows));
  Probed around(std::move(view.element));
  rows.push_back(around.probe);
  TestWindow window(std::move(around.element));
  window.Paint();
  std::vector<std::pair<int, int>> counts;
  counts.reserve(rows.size());
  for (const Probe* row : rows) {
    counts.emplace_back(row->measures(), row->arranges());
  }
  Wheel(window, 500);
  window.Paint();
  Wheel(window, -100);
  window.Paint();
  CHECK(view.offset() == 400);
  CHECK(std::ranges::equal(rows, counts, {}, [](const Probe* row) {
    return std::pair(row->measures(), row->arranges());
  }));
}

TEST_CASE("only what is in view is painted") {
  View view(Boxes(1000, 20));
  TestWindow window(std::move(view.element));
  // Five rows and the indicator.
  CHECK(Rects(window.Paint()).size() == 6);
  Wheel(window, 10);
  CHECK(Rects(window.Paint()).size() == 7);
}

TEST_CASE("a child that reaches past its parent into view is painted") {
  // The first box of the content is 10 high and holds one of 80.
  auto tall = std::make_unique<Probed>(50, 80);
  auto column = Column({}, std::move(tall->element));
  View view(Column({}, WithHeight(10, std::move(column)), Probed(10, 200).element));
  TestWindow window(std::move(view.element));
  window.Paint();
  Wheel(window, 40);
  const std::vector<RoundedRect> rects = Rects(window.Paint());
  CHECK(std::ranges::any_of(rects, [](const RoundedRect& r) { return r.rect.height == 80; }));
}

TEST_CASE("widgets outside the window are not painted") {
  TestWindow window(Boxes(10));
  CHECK(Rects(window.Paint()).size() == 4);
}

TEST_CASE("a long text in a Scroll draws only the lines around the view") {
  std::string text;
  for (int line = 0; line < 1000; ++line) {
    text += "a\n";
  }
  TestWindow window(Scroll(Text(text)));
  window.Paint();
  Wheel(window, 5000);
  const std::vector<GlyphRun> runs = Runs(window.Paint());
  CHECK(runs.size() < 20);
  // The view is filled from top to bottom.
  CHECK(std::ranges::any_of(runs, [](const GlyphRun& run) { return run.origin.y < 20; }));
  CHECK(std::ranges::any_of(runs, [](const GlyphRun& run) { return run.origin.y > 100; }));
}

TEST_CASE("clips nest in the frame") {
  View inner(Boxes(5));
  View outer(Column({}, Probed(10, 70).element, WithHeight(60, std::move(inner.element))));
  TestWindow window(std::move(outer.element));
  const auto clips = [&window] {
    std::vector<std::optional<Rect>> list;
    for (const FrameItem& item : window.Paint().items) {
      if (const auto* clip = std::get_if<SetClip>(&item)) {
        list.push_back(clip->rect);
      }
    }
    return list;
  };
  const Rect window_rect{.width = 200, .height = 100};
  CHECK(clips() == std::vector<std::optional<Rect>>{
                     window_rect, Rect{.y = 70, .width = 200, .height = 30}, window_rect, {}});
  Wheel(window, 30);
  CHECK(clips() == std::vector<std::optional<Rect>>{
                     window_rect, Rect{.y = 40, .width = 200, .height = 60}, window_rect, {}});
}

TEST_CASE("the content moves by whole physical pixels") {
  View view(Boxes(10));
  TestWindow window(std::move(view.element));
  window.Paint(200, 100, 1.25F);
  Wheel(window, 0.3F);
  CHECK(Rects(window.Paint(200, 100, 1.25F)).at(0).rect.y == 0);
}

TEST_CASE("boxes keep their height in physical pixels while they scroll") {
  // Heights that put edges half way between two pixels, where rounding is decided by the last bit.
  for (const auto& [scale, height] :
       {std::pair{1.25F, 10.0F}, std::pair{1.5F, 11.0F}, std::pair{1.75F, 10.0F}}) {
    CAPTURE(scale);
    const auto pixels = [scale](float length) {
      return static_cast<int64_t>(std::lround(length * scale));
    };
    const auto edge = [scale, height](int box) {
      return static_cast<int64_t>(std::floor((static_cast<float>(box) * height * scale) + 0.5F));
    };
    for (int step = 0; step < 200; ++step) {
      Frame frame{.scale = scale};
      Painter painter(frame, {.width = 100, .height = 1000}, kLight, {});
      const float offset = static_cast<float>(step) * 0.17F;
      painter.PushClip({.width = 100, .height = 1000}, {.y = offset});
      for (int box = 0; box < 8; ++box) {
        painter.DrawRect(
          {.rect = {.y = static_cast<float>(box) * height, .width = 10, .height = height}});
      }
      const std::vector<RoundedRect> rects = Rects(frame);
      const auto moved = static_cast<int64_t>(std::floor((offset * scale) + 0.5F));
      for (int box = 0; box < 8; ++box) {
        const Rect& rect = rects.at(static_cast<std::size_t>(box)).rect;
        CHECK(pixels(rect.y) == edge(box) - moved);
        CHECK(pixels(rect.height) == edge(box + 1) - edge(box));
      }
    }
  }
}

TEST_CASE("text stays in its box while they scroll at a fractional scale") {
  constexpr float kScale = 1.25F;
  std::string clicked;
  View view(Buttons(10, clicked));
  TestWindow window(std::move(view.element));
  const auto distance = [&window] {
    const Frame frame = window.Paint(200, 100, kScale);
    return Runs(frame).at(0).origin.y - Rects(frame).at(0).rect.y;
  };
  const float still = distance();
  for (int step = 0; step < 20; ++step) {
    Wheel(window, 1);
    CHECK(std::abs(distance() - still) <= 1 / kScale);
  }
  CHECK(view.offset() == 20);
}

TEST_CASE("a scroll to the side goes down to the end of a text in a part of the width") {
  const std::string words = "one two three four five six seven eight nine ten eleven twelve";
  Probed below(5, 5);
  const Probe* after = below.probe;
  TestWindow window(Column({}, Scroll(Column({}, Percent(Text(words), 50)), {.horizontal = true}),
                           std::move(below.element)));
  window.Paint(200, 400);
  CHECK(after->bounds().y == TextSize(words, TextSize(words).width / 2).height);
  // In a view that is wider than the content, the part is of the view.
  window.Paint(500, 400);
  CHECK(after->bounds().y == TextSize(words, 250).height);
  window.Paint(1000, 400);
  CHECK(after->bounds().y == LineHeight());
}

TEST_CASE("a scrolled clip is on the same pixels as what it draws") {
  Frame frame{.scale = 1.25F};
  Painter painter(frame, {.width = 100, .height = 100}, kLight, {});
  painter.PushClip({.width = 100, .height = 100}, {.y = 3});
  const Rect area{.y = 13, .width = 50, .height = 10.3F};
  painter.DrawRect({.rect = area});
  painter.PushClip(area, {});
  const auto rect = std::get<RoundedRect>(frame.items.at(1)).rect;
  CHECK(std::get<SetClip>(frame.items.at(2)).rect == rect);
  // What ends where the clip begins has no pixel in it.
  CHECK_FALSE(painter.Visible({.y = 2.7F, .width = 50, .height = 10.3F}));
}

TEST_CASE("a stroke scrolls by whole physical pixels and keeps its shape") {
  Frame frame{.scale = 1.25F};
  Painter painter(frame, {.width = 100, .height = 100}, kLight, {});
  const Stroke stroke{.from = {.x = 10.3F, .y = 20}, .to = {.x = 30, .y = 40.7F}, .width = 2};
  painter.DrawStroke(stroke);
  // 3 logical pixels are 3.75 physical ones, which are moved by as 4.
  painter.PushClip({.width = 100, .height = 100}, {.x = 3, .y = 3});
  painter.DrawStroke(stroke);
  painter.PopClip();
  painter.DrawStroke(stroke);

  const auto still = std::get<Stroke>(frame.items.at(0));
  CHECK(still.from == stroke.from);
  CHECK(still.to == stroke.to);
  CHECK(std::get<SetClip>(frame.items.at(1)).rect == Rect{.width = 100, .height = 100});
  const auto moved = std::get<Stroke>(frame.items.at(2));
  CHECK(moved.from.x == doctest::Approx(10.3F - 3.2F));
  CHECK(moved.from.y == doctest::Approx(20 - 3.2F));
  CHECK(moved.to.x == doctest::Approx(30 - 3.2F));
  CHECK(moved.to.y == doctest::Approx(40.7F - 3.2F));
  CHECK(moved.width == 2);
  CHECK(std::get<Stroke>(frame.items.at(4)).from == stroke.from);
}

TEST_CASE("what is scrolled out of a Scroll cannot be hit") {
  std::string clicked;
  View view(Buttons(10, clicked));
  // The Scroll is asked before the box above it, and nothing is below it.
  TestWindow window(Column({}, Probed(10, 10).element, WithHeight(60, std::move(view.element))));
  window.Paint();
  const auto click = [&window](float y) {
    Press(window, 10, y);
    Release(window, 10, y);
  };
  click(75);
  CHECK(clicked.empty());
  Wheel(window, 2 * ButtonHeight(), 20);
  window.Paint();
  click(5);
  click(75);
  CHECK(clicked.empty());
  click(15);
  CHECK(clicked == "2");
}

TEST_CASE("positions of pointer events are in the coordinates of the widget") {
  auto target = std::make_unique<Recorder>(300, Probed(10, 10).element);
  Recorder* const recorder = target.get();
  View view(Column({}, Element(std::move(target))));
  TestWindow window(std::move(view.element));
  window.Paint();
  Wheel(window, 25);
  window.Paint();
  window.root.OnPointer({.position = {.x = 120, .y = 40}});
  REQUIRE(!recorder->positions.empty());
  CHECK(recorder->positions.back() == Point{.x = 120, .y = 65});
}

TEST_CASE("the widget that a scroll brings under a still pointer is hovered") {
  std::string clicked;
  View view(Buttons(10, clicked));
  TestWindow window(std::move(view.element));
  window.Paint();
  Send(window, PointerAction::kMove, 10, 5);
  CHECK(Rects(window.Paint()).at(0).fill == kLightTheme.button_hovered);
  // The second button comes to where the first was.
  Wheel(window, ButtonHeight(), 5);
  const std::vector<RoundedRect> rects = Rects(window.Paint());
  CHECK(std::ranges::count(rects, kLightTheme.button_hovered, &RoundedRect::fill) == 1);
  const auto hovered = std::ranges::find(rects, kLightTheme.button_hovered, &RoundedRect::fill);
  REQUIRE(hovered != rects.end());
  CHECK(Contains(hovered->rect, {.x = 10, .y = 5}));
  Press(window, 10, 5);
  Release(window, 10, 5);
  CHECK(clicked == "1");
}

TEST_CASE("what a new window size brings under the pointer is hovered in the same frame") {
  std::string clicked;
  View view(Buttons(10, clicked));
  TestWindow window(std::move(view.element));
  window.Paint();
  Wheel(window, 1000);
  window.Paint();
  Send(window, PointerAction::kMove, 10, 50);
  window.Paint();
  window.host.invalidations = 0;
  // The content stays at its end, so a higher window moves it down.
  const std::vector<RoundedRect> rects = Rects(window.Paint(200, 100 + ButtonHeight()));
  const auto hovered = std::ranges::find(rects, kLightTheme.button_hovered, &RoundedRect::fill);
  REQUIRE(hovered != rects.end());
  CHECK(Contains(hovered->rect, {.x = 10, .y = 50}));
  CHECK(window.host.invalidations == 0);
}

TEST_CASE("a press stays on its button while the Scroll scrolls") {
  std::string clicked;
  View view(Buttons(10, clicked));
  TestWindow window(std::move(view.element));
  window.Paint();
  Press(window, 10, 5);
  Wheel(window, ButtonHeight(), 5);
  const std::vector<RoundedRect> rects = Rects(window.Paint());
  // Nothing is hovered, as the pointer is on another button now.
  CHECK(std::ranges::count(rects, kLightTheme.button, &RoundedRect::fill) ==
        static_cast<int64_t>(rects.size()) - 1);
  CHECK(view.offset() == ButtonHeight());
  SUBCASE("a release there does not click") {
    Release(window, 10, 5);
    CHECK(clicked.empty());
  }
  SUBCASE("scrolled back, the release clicks") {
    Wheel(window, -ButtonHeight(), 5);
    window.Paint();
    Release(window, 10, 5);
    CHECK(clicked == "0");
  }
}

TEST_CASE("keys scroll a Scroll that has the focus itself") {
  View view(Boxes(20));
  TestWindow window(std::move(view.element));
  window.root.OnFocusChange(true);
  window.Paint();
  CHECK(std::ranges::none_of(Rects(window.Paint()), HasRing));
  Down(window, Key::kTab);
  CHECK(std::ranges::any_of(Rects(window.Paint()), HasRing));
  Down(window, Key::kDown);
  CHECK(view.offset() == style::kScrollLine);
  Down(window, Key::kUp);
  CHECK(view.offset() == 0);
  Down(window, Key::kPageDown);
  CHECK(view.offset() == 100 - style::kScrollLine);
  Down(window, Key::kPageUp);
  CHECK(view.offset() == 0);
  Down(window, Key::kEnd);
  CHECK(view.offset() == 500);
  Down(window, Key::kHome);
  CHECK(view.offset() == 0);
  Down(window, Key::kDown, {.control = true});
  window.root.OnKey({.key = Key::kDown, .pressed = false});
  CHECK(view.offset() == 0);
}

TEST_CASE("keys that a widget in a Scroll does not take scroll it, then the one around it") {
  std::string clicked;
  View inner(Buttons(3, clicked));
  Widget* const inner_widget = inner.widget;
  View outer(Column({}, WithHeight(60, std::move(inner.element)), Probed(10, 200).element));
  TestWindow window(std::move(outer.element));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  window.Paint();
  Down(window, Key::kEnd);
  CHECK(inner_widget->scroll_offset().y == (3 * ButtonHeight()) - 60);
  CHECK(outer.offset() == 0);
  Down(window, Key::kEnd);
  CHECK(outer.offset() == 160);
}

TEST_CASE("a Scroll can have the focus only if it does not fit and nothing in it can") {
  std::string clicked;
  View fits(Boxes(2));
  View buttons(Buttons(10, clicked));
  View plain(Boxes(10));
  Widget* const widgets[] = {fits.widget, buttons.widget, plain.widget};
  TestWindow window(
    Row({}, std::move(fits.element), std::move(buttons.element), std::move(plain.element)));
  window.Paint(400, 100);
  CHECK(!widgets[0]->focusable());
  CHECK(!widgets[1]->focusable());
  CHECK(widgets[2]->focusable());
}

TEST_CASE("a Scroll around what only a press gives the focus to is still a tab stop") {
  class PressOnly : public Control {
   public:
    using Control::Control;

    bool tab_stop() const override { return false; }
  };
  Log log;
  auto inside = std::make_unique<PressOnly>(&log, "p");
  View view(Column({}, Element(std::move(inside)), Probed(10, 200).element));
  Widget* const widget = view.widget;
  TestWindow window(std::move(view.element));
  window.Paint();
  CHECK(widget->focusable());
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  Down(window, Key::kEnd);
  CHECK(widget->scroll_offset().y > 0);
}

TEST_CASE("a Scroll whose content fits again loses the focus, and Tab goes on from it") {
  std::string clicked;
  const auto button = [&clicked](const std::string& name) {
    return Button({.label = name, .on_click = [&clicked, name] { clicked += name; }});
  };
  View view(Boxes(10));
  // Buttons have the color of the ring in their rectangles too, but no border of it.
  const auto ring = [](const RoundedRect& rect) { return rect.border_width > 0; };
  TestWindow window(Column({}, button("a"), Grow(std::move(view.element)), button("b")));
  window.root.OnFocusChange(true);
  window.Paint(200, 200);
  Down(window, Key::kTab);
  Down(window, Key::kTab);
  CHECK(std::ranges::any_of(Rects(window.Paint(200, 200)), ring));
  // Without the ring of the Scroll: all the boxes now fit.
  CHECK(std::ranges::none_of(Rects(window.Paint(200, 1000)), ring));
  Down(window, Key::kTab);
  Down(window, Key::kEnter);
  CHECK(clicked == "b");
}

TEST_CASE("Tab scrolls the focused widget into view, and no further than needed") {
  std::string clicked;
  View view(Buttons(10, clicked));
  TestWindow window(std::move(view.element));
  window.root.OnFocusChange(true);
  window.Paint();
  const float height = ButtonHeight();
  const auto tab = [&window](bool backwards = false) {
    Down(window, Key::kTab, {.shift = backwards});
    window.Paint();
  };
  tab();
  CHECK(view.offset() == 0);
  for (int i = 0; i < 5; ++i) {
    tab();
  }
  CHECK(view.offset() == doctest::Approx((6 * height) - 100));
  tab(true);
  CHECK(view.offset() == doctest::Approx((6 * height) - 100));
  for (int i = 0; i < 4; ++i) {
    tab(true);
  }
  CHECK(view.offset() == 0);
  // Backwards from the first to the last.
  tab(true);
  CHECK(view.offset() == doctest::Approx((10 * height) - 100));
  // Up to the top edge of the fourth, and not further.
  for (int i = 0; i < 6; ++i) {
    tab(true);
  }
  CHECK(view.offset() == doctest::Approx(3 * height));
  // Scrolled away it stays there, until the focus moves again.
  Wheel(window, -1000);
  window.Paint();
  window.Paint();
  CHECK(view.offset() == 0);
  for (int i = 0; i < 5; ++i) {
    tab();
  }
  CHECK(view.offset() == doctest::Approx((9 * height) - 100));
}

TEST_CASE("Tab brings the only focusable widget back into view") {
  View view(Column({}, Button({.label = "a"}), Probed(10, 300).element));
  TestWindow window(std::move(view.element));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  window.Paint();
  Wheel(window, 200);
  window.Paint();
  CHECK(view.offset() == 200);
  window.host.invalidations = 0;
  Down(window, Key::kTab);
  CHECK(window.host.invalidations == 1);
  window.Paint();
  CHECK(view.offset() == 0);
}

TEST_CASE("a press does not scroll what it focuses into view") {
  std::string clicked;
  View view(Buttons(10, clicked));
  TestWindow window(std::move(view.element));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 10, 99);
  Release(window, 10, 99);
  window.Paint();
  CHECK(view.offset() == 0);
}

TEST_CASE("Tab scrolls through nested Scrolls") {
  std::string clicked;
  View inner(Buttons(10, clicked));
  Widget* const inner_widget = inner.widget;
  View outer(Column({}, Probed(10, 300).element, WithHeight(60, std::move(inner.element)),
                    Probed(10, 300).element));
  TestWindow window(std::move(outer.element));
  window.root.OnFocusChange(true);
  window.Paint();
  for (int i = 0; i < 6; ++i) {
    Down(window, Key::kTab);
    window.Paint();
  }
  // The sixth button is at the bottom of the inner one, which ends at the bottom of the window.
  CHECK(inner_widget->scroll_offset().y == doctest::Approx((6 * ButtonHeight()) - 60));
  CHECK(outer.offset() == doctest::Approx(260));
  Press(window, 10, 99);
  Release(window, 10, 99);
  CHECK(clicked == "5");
}

TEST_CASE("the indicator shows how much is in view and where") {
  View view(Boxes(10));
  TestWindow window(std::move(view.element));
  const auto indicator = [&window](float height = 100) {
    return Rects(window.Paint(200, height)).back();
  };
  const float x = 200 - style::kScrollbarMargin - style::kScrollbarWidth;
  const float track = 100 - (2 * style::kScrollbarMargin);
  RoundedRect shown = indicator();
  CHECK(HasIndicator(shown));
  CHECK(shown.rect == Rect{.x = x, .y = 2, .width = style::kScrollbarWidth, .height = 32});
  CHECK(shown.radius == style::kScrollbarWidth / 2);
  Wheel(window, 1000);
  shown = indicator();
  CHECK(shown.rect.y + shown.rect.height == doctest::Approx(2 + track));
  CHECK(!HasIndicator(indicator(300)));
  // In a low window it has a least length.
  CHECK(indicator(40).rect.height == style::kScrollbarMinLength);
  CHECK(indicator(10).rect.height == 6);
}

TEST_CASE("the rows of a For and the content of an If are painted and scroll") {
  const Signal<std::vector<int>> rows({0, 1, 2, 3, 4, 5, 6, 7, 8, 9});
  const auto list = [rows] {
    return For(
      rows, [](int row) { return row; },
      [](const Signal<int>& row) {
        return If(true, [row] { return Text([row] { return std::to_string(row.get()); }); });
      });
  };
  const auto painted = [](TestWindow& window) { return Runs(window.Paint(100, 40)).size(); };
  SUBCASE("directly in a Scroll") {
    TestWindow window(Scroll(list()));
    const size_t visible = painted(window);
    CHECK(visible > 0);
    CHECK(visible < 10);
    window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 1000}});
    CHECK(painted(window) > 0);
  }
  SUBCASE("in a Column") {
    TestWindow window(Scroll(Column({}, list())));
    const size_t visible = painted(window);
    CHECK(visible > 0);
    CHECK(visible < 10);
    // A row that comes later is laid out and painted too.
    rows.set({0});
    CHECK(painted(window) == 1);
    rows.set({0, 1});
    CHECK(painted(window) == 2);
  }
}

// Turns the wheel by `notches`.
void Turn(TestWindow& window, float notches, float y = 10) {
  window.root.OnScroll(
    {.position = {.x = 10, .y = y}, .delta = {.y = 48 * notches}, .wheel = true});
}

// Paints one frame every 10 ms for as long as they are asked for, and returns what `read` says
// after each.
std::vector<float> Glide(TestWindow& window, const std::function<float()>& read) {
  std::vector<float> seen;
  int asked = -1;
  while (window.host.invalidations != asked && seen.size() < 100) {
    asked = window.host.invalidations;
    window.host.now += std::chrono::milliseconds(10);
    window.Paint();
    seen.push_back(read());
  }
  return seen;
}

TEST_CASE("a notch of the wheel glides there, slowing down, and then nothing is painted") {
  View view(Boxes(20));
  const auto offset = [widget = &view] { return widget->offset(); };
  TestWindow window(std::move(view.element));
  window.Paint();
  Turn(window, 1);
  CHECK(offset() == 0);
  const std::vector<float> seen = Glide(window, offset);
  CHECK(seen.size() == 14);  // Of 10 ms each. The last bit is taken in one step.
  CHECK(std::ranges::is_sorted(seen));
  CHECK(seen[0] > 5);
  CHECK(seen[0] < 48);
  CHECK(seen.back() == doctest::Approx(48).epsilon(0.001));

  // More notches on the way add up, and one the other way turns around at once.
  Turn(window, 1);
  window.host.now += std::chrono::milliseconds(50);
  window.Paint();
  Turn(window, 1);
  CHECK(Glide(window, offset).back() == doctest::Approx(144).epsilon(0.001));
  Turn(window, 2);
  window.host.now += std::chrono::milliseconds(20);
  window.Paint();
  const float turned = offset();
  Turn(window, -1);
  CHECK(Glide(window, offset).back() == doctest::Approx(turned - 48).epsilon(0.001));
}

TEST_CASE("a notch of the wheel jumps there for a user who wants less motion") {
  View view(Boxes(20));
  TestWindow window(std::move(view.element));
  window.Paint();
  window.root.set_reduced_motion(true);
  Turn(window, 1);
  CHECK(view.offset() == doctest::Approx(48));
  window.Paint();
  window.host.invalidations = 0;
  window.Paint();
  CHECK(window.host.invalidations == 0);
}

TEST_CASE("a glide stops at the end, and the next notch goes to the view around") {
  View inner(Boxes(5));
  View outer(Column({}, [&] {
    std::vector<Element> parts;
    parts.push_back(Box({.height = 60}, std::move(inner.element)));
    parts.push_back(Boxes(10));
    return parts;
  }()));
  const auto inside = [&inner] { return inner.offset(); };
  const auto outside = [&outer] { return outer.offset(); };
  TestWindow window(std::move(outer.element));
  window.Paint();
  Turn(window, 3);
  const std::vector<float> seen = Glide(window, inside);
  CHECK(seen.size() < 15);
  CHECK(seen.back() == 90);
  CHECK(outside() == 0);
  Turn(window, 1);
  CHECK(Glide(window, outside).back() == doctest::Approx(48).epsilon(0.001));
  CHECK(inside() == 90);
}

TEST_CASE("a press, a key and the fingers stop a glide, and so does the end of its view") {
  const Signal<bool> open{true};
  const Signal<bool> dialog{false};
  View* view = nullptr;
  std::optional<View> made;
  TestWindow window(Column({}, [&] {
    std::vector<Element> parts;
    parts.push_back(If(open, [&] {
      made.emplace(Boxes(20));
      view = &*made;
      return Box({.height = 90}, std::move(made->element));
    }));
    parts.push_back(Dialog({.open = dialog}, [] { return Button({.label = "ok"}); }));
    return parts;
  }()));
  window.root.OnFocusChange(true);
  window.Paint();
  Turn(window, 2);
  window.host.now += std::chrono::milliseconds(20);
  window.Paint();
  const float before = view->offset();
  REQUIRE(before > 0);
  const auto offset = [&view] { return view->offset(); };
  SUBCASE("a press") {
    Press(window, 10, 10);
    CHECK(Glide(window, offset).back() == before);
  }
  SUBCASE("a key") {
    Down(window, Key::kEscape);
    CHECK(Glide(window, offset).back() == before);
  }
  SUBCASE("the fingers") {
    Wheel(window, 5);
    CHECK(Glide(window, offset).back() == before + 5);
  }
  SUBCASE("a dialog") {
    dialog.set(true);
    CHECK(Glide(window, offset).back() == before);
  }
  SUBCASE("the view is gone") {
    open.set(false);
    Glide(window, [] { return 0.0F; });
  }
}

TEST_CASE("after a way there and back, the next notch goes to the view around") {
  for (const int notches : {1, 2, 3, 4, 5, 6, 7}) {
    CAPTURE(notches);
    View inner(Boxes(40));
    View outer(Column({}, [&] {
      std::vector<Element> parts;
      parts.push_back(Boxes(2));
      parts.push_back(Box({.height = 60}, std::move(inner.element)));
      parts.push_back(Boxes(10));
      return parts;
    }()));
    const auto outside = [&outer] { return outer.offset(); };
    TestWindow window(std::move(outer.element));
    window.Paint();
    Wheel(window, 60);
    window.Paint();
    for (const float way : {1.0F, -1.0F}) {
      for (int i = 0; i < notches; ++i) {
        Turn(window, way);
        window.host.now += std::chrono::microseconds(16667);
        window.Paint();
      }
      Glide(window, outside);
    }
    REQUIRE(outside() == 60);
    REQUIRE(inner.offset() < 0.001F);
    Turn(window, -1);
    CHECK(Glide(window, outside).back() == doctest::Approx(12).epsilon(0.001));
  }
}

TEST_CASE("a notch back before the first frame takes back the one before") {
  View view(Boxes(20));
  const auto offset = [widget = &view] { return widget->offset(); };
  TestWindow window(std::move(view.element));
  window.Paint();
  Turn(window, 1);
  Turn(window, -1);
  CHECK(Glide(window, offset).back() == 0);
}

TEST_CASE("a drag of the scrollbar ends a glide") {
  View view(Boxes(20));
  const auto offset = [widget = &view] { return widget->offset(); };
  TestWindow window(std::move(view.element));
  window.Paint();
  Press(window, 195, 10);
  Turn(window, 1);
  Send(window, PointerAction::kMove, 195, 20);
  const float dragged = offset();
  REQUIRE(dragged > 0);
  CHECK(Glide(window, offset).back() == dragged);
}

void Swipe(TestWindow& window, Point delta) {
  window.root.OnScroll({.position = {.x = 10, .y = 10}, .delta = delta});
}

void Lift(TestWindow& window, Point velocity) {
  window.root.OnScroll({.position = {.x = 10, .y = 10}, .velocity = velocity});
}

TEST_CASE("the view goes on at the speed of the fingers that left the touchpad, and slows down") {
  View view(Boxes(100));
  const auto offset = [widget = &view] { return widget->offset(); };
  TestWindow window(std::move(view.element));
  window.Paint();
  Wheel(window, 20);
  Lift(window, {.x = 100, .y = 900});
  const std::vector<float> seen = Glide(window, offset);
  // 10 ms at 900 pixels per second.
  CHECK(seen[0] == doctest::Approx(29).epsilon(0.01));
  CHECK(std::ranges::is_sorted(seen));
  // The last half pixel, which would take 7 more frames, is taken in one step.
  CHECK(seen.size() == 89);
  CHECK(offset() == doctest::Approx(320).epsilon(0.001));
  // Nothing is painted after that.
  CHECK(Glide(window, offset).size() == 1);
}

TEST_CASE("a list that waits for its layout leaves what goes to the side to the view around") {
  const auto list = [] {
    return ListView(
      std::vector<int>(1000, 0), [i = 0](int /*item*/) mutable { return i++; },
      [](const Signal<int>&) { return Probed(50, 20).element; });
  };
  View outer(
    Scroll(Column({}, Box({.height = 60}, list()), Probed(1000, 10).element), {.horizontal = true})
      .Take());
  TestWindow window(std::move(outer.element));
  window.Paint();
  Wheel(window, 500);
  Lift(window, {.x = 900});
  Glide(window, [&outer] { return outer.widget->scroll_offset().x; });
  CHECK(outer.widget->scroll_offset().x == doctest::Approx(300).epsilon(0.001));
}

TEST_CASE("fingers that were about to rest leave the view where it is") {
  View view(Boxes(100));
  TestWindow window(std::move(view.element));
  window.Paint();
  Lift(window, {.y = 49});
  CHECK(window.host.invalidations == 0);
  // At an end neither.
  Lift(window, {.y = -900});
  CHECK(window.host.invalidations == 0);
}

TEST_CASE("the fingers, a press, a key and the wheel take over a view that goes on by itself") {
  View view(Boxes(200));
  const auto offset = [widget = &view] { return widget->offset(); };
  TestWindow window(std::move(view.element));
  window.root.OnFocusChange(true);
  window.Paint();
  Lift(window, {.y = 900});
  window.host.now += std::chrono::milliseconds(100);
  window.Paint();
  const float before = offset();
  REQUIRE(before > 50);
  SUBCASE("the fingers") {
    Wheel(window, 5);
    CHECK(Glide(window, offset).back() == before + 5);
  }
  SUBCASE("the fingers, even across") {
    Swipe(window, {.x = 5});
    CHECK(Glide(window, offset).back() == before);
  }
  SUBCASE("a press") {
    Press(window, 10, 10);
    CHECK(Glide(window, offset).back() == before);
  }
  SUBCASE("a key") {
    Down(window, Key::kEscape);
    CHECK(Glide(window, offset).back() == before);
  }
  SUBCASE("the wheel, in its own time") {
    Turn(window, 1);
    CHECK(Glide(window, offset).size() < 20);
    CHECK(offset() == doctest::Approx(before + 48).epsilon(0.001));
  }
  SUBCASE("the wheel, the other way") {
    Turn(window, -1);
    CHECK(Glide(window, offset).back() == doctest::Approx(before - 48).epsilon(0.001));
  }
  SUBCASE("faster fingers") {
    Lift(window, {.y = 1e9F});
    // Held back to 8000 pixels per second.
    CHECK(Glide(window, offset).back() == doctest::Approx(before + (8000.0F / 3)).epsilon(0.001));
  }
}

TEST_CASE("many glides there and back end where they started, whenever their frames come") {
  std::optional<View> view;
  SUBCASE("in a Scroll") { view.emplace(Boxes(100)); }
  SUBCASE("in a ListView") {
    view.emplace(ListView(
                   std::vector<int>(1, 0), [](int item) { return item; },
                   [](const Signal<int>&) { return Boxes(100); })
                   .Take());
  }
  TestWindow window(std::move(view->element));
  window.Paint();
  constexpr int kNotches = 10;
  for (int run = 0; run < 50; ++run) {
    for (int i = 0; i < 2 * kNotches; ++i) {
      Turn(window, i < kNotches ? 1 : -1);
      // The first frame comes at another time after each notch.
      window.host.now += std::chrono::microseconds(((run * 1009) + (i * 2741)) % 16667);
      window.Paint();
      for (int frame = 0; frame < 10; ++frame) {
        window.host.now += std::chrono::microseconds(16667);
        window.Paint();
      }
    }
    CAPTURE(run);
    REQUIRE_FALSE(view->widget->CanScroll({.y = -48}));
  }
}

// A Scroll of 200 by 100 that scrolls to the side too.
View Wide(float width, float height, ScrollOptions options = {}) {
  options.horizontal = true;
  return View(Scroll(Probed(width, height).element, std::move(options)).Take());
}

TEST_CASE("a Scroll moves to the side only if told to") {
  View view = Wide(500, 60);
  TestWindow window(std::move(view.element));
  window.Paint();
  Swipe(window, {.x = -10});
  CHECK(view.widget->scroll_offset() == Point{});
  Swipe(window, {.x = 30});
  CHECK(view.widget->scroll_offset() == Point{.x = 30});
  CHECK(Rects(window.Paint()).at(0).rect == Rect{.x = -30, .width = 500, .height = 100});
  Swipe(window, {.x = 1000});
  CHECK(view.widget->scroll_offset() == Point{.x = 300});

  View other(Probed(500, 60).element);
  TestWindow vertical(std::move(other.element));
  vertical.Paint();
  Swipe(vertical, {.x = 30});
  CHECK(other.widget->scroll_offset() == Point{});
}

TEST_CASE("content that is narrower than a Scroll to the side gets its width, and wraps there") {
  View view = Wide(50, 60);
  TestWindow window(std::move(view.element));
  CHECK(Rects(window.Paint()).at(0).rect.width == 200);

  // A line that does not fit is not wrapped, but is without `horizontal`.
  const std::string line = "one two three four five six seven eight nine ten eleven twelve";
  TestWindow wide(Scroll(Text(line), {.horizontal = true}));
  CHECK(Runs(wide.Paint()).size() == 1);
  TestWindow wrapped(Scroll(Text(line)));
  CHECK(Runs(wrapped.Paint()).size() > 1);
}

TEST_CASE("fingers that go mostly one way scroll only that way") {
  View view = Wide(500, 500);
  TestWindow window(std::move(view.element));
  window.Paint();
  Swipe(window, {.x = 2, .y = 10});
  CHECK(view.widget->scroll_offset() == Point{.y = 10});
  Swipe(window, {.x = 10, .y = 2});
  CHECK(view.widget->scroll_offset() == Point{.x = 10, .y = 10});
  Swipe(window, {.x = 10, .y = 8});
  CHECK(view.widget->scroll_offset() == Point{.x = 20, .y = 18});
}

TEST_CASE("each axis goes to the innermost view that can scroll along it") {
  View inner = Wide(500, 40);
  View outer(Column({}, std::move(inner.element), Boxes(10)));
  TestWindow window(std::move(outer.element));
  window.Paint();
  Swipe(window, {.x = 10, .y = 10});
  CHECK(inner.widget->scroll_offset() == Point{.x = 10});
  CHECK(outer.widget->scroll_offset() == Point{.y = 10});
  // The glides of a wheel too, at the same time.
  window.root.OnScroll(
    {.position = {.x = 10, .y = 10}, .delta = {.x = 48, .y = 48}, .wheel = true});
  Glide(window, [&outer] { return outer.offset(); });
  CHECK(inner.widget->scroll_offset().x == doctest::Approx(58).epsilon(0.001));
  CHECK(outer.widget->scroll_offset().y == doctest::Approx(58).epsilon(0.001));
}

TEST_CASE("the indicator at the bottom shows and moves the view to the side") {
  View view = Wide(400, 60);
  TestWindow window(std::move(view.element));
  RoundedRect bar = Rects(window.Paint()).back();
  REQUIRE(HasIndicator(bar));
  CHECK(bar.rect == Rect{.x = 2, .y = 94, .width = 98, .height = 4});
  // Half of the way of the indicator is half of that of the content.
  Press(window, 10, 95);
  Send(window, PointerAction::kMove, 10 + 49, 95);
  CHECK(view.widget->scroll_offset().x == doctest::Approx(100));
  Release(window, 10 + 49, 95);
  // A press beside it scrolls by a page.
  window.Paint();
  Press(window, 190, 95);
  CHECK(view.widget->scroll_offset().x == 200);
}

TEST_CASE("the two indicators leave the corner to neither") {
  View view = Wide(400, 200);
  TestWindow window(std::move(view.element));
  const std::vector<RoundedRect> rects = Rects(window.Paint());
  REQUIRE(rects.size() == 3);
  const Rect& bottom = rects[1].rect;
  const Rect& side = rects[2].rect;
  CHECK(bottom.width == doctest::Approx((200 - 24 - 4) * 0.5F));
  CHECK(side.height == doctest::Approx((100 - 24 - 4) * 0.5F));
  // The corner belongs to the content.
  Press(window, 195, 95);
  Send(window, PointerAction::kMove, 100, 50);
  Release(window, 100, 50);
  CHECK(view.widget->scroll_offset() == Point{});
  // A drag of one that goes over the other moves only the first.
  Press(window, 10, 95);
  Send(window, PointerAction::kMove, 195, 40);
  CHECK(view.widget->scroll_offset() == Point{.x = 200});
}

TEST_CASE("Left and Right scroll to the side while the focus is in the view") {
  View view = Wide(500, 60);
  TestWindow window(std::move(view.element));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  Down(window, Key::kRight);
  Down(window, Key::kRight);
  CHECK(view.widget->scroll_offset() == Point{.x = 2 * style::kScrollLine});
  Down(window, Key::kLeft);
  CHECK(view.widget->scroll_offset() == Point{.x = style::kScrollLine});
  Down(window, Key::kLeft);
  Down(window, Key::kLeft);
  CHECK(view.widget->scroll_offset() == Point{});
}

TEST_CASE("Tab brings a widget to the side into view, and a click finds it there") {
  std::string clicked;
  std::vector<Element> row;
  row.push_back(Button({.label = "a", .on_click = [&clicked] { clicked += 'a'; }}));
  row.push_back(Probed(400, 10).element);
  row.push_back(Button({.label = "b", .on_click = [&clicked] { clicked += 'b'; }}));
  View view(Scroll(Row({}, std::move(row)), {.horizontal = true}).Take());
  TestWindow window(std::move(view.element));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  window.Paint();
  CHECK(view.widget->scroll_offset().x == 0);
  Down(window, Key::kTab);
  window.Paint();
  const float end = view.widget->scroll_offset().x;
  CHECK(end > 200);
  Press(window, 190, 10);
  Release(window, 190, 10);
  CHECK(clicked == "b");
  Down(window, Key::kTab);
  window.Paint();
  CHECK(view.widget->scroll_offset().x == 0);
}

TEST_CASE("the offset to the side follows content that shrinks") {
  const Signal<std::string> text(std::string(200, 'm'));
  View view(Scroll(Text(text), {.horizontal = true}).Take());
  TestWindow window(std::move(view.element));
  window.Paint();
  Swipe(window, {.x = 100000});
  CHECK(view.widget->scroll_offset().x > 200);
  text.set("m");
  window.Paint();
  CHECK(view.widget->scroll_offset() == Point{});
}

TEST_CASE("the slowest movements of the fingers add up") {
  View view(Boxes(20));
  TestWindow window(std::move(view.element));
  window.Paint();
  for (int i = 0; i < 256; ++i) {
    Wheel(window, 1.0F / 256);
  }
  CHECK(view.offset() == 1);
}

TEST_CASE("content lower than the view fills it, and higher content keeps its height") {
  Probed top(10, 30);
  Probed rest(10, 50);
  const Widget& grown = *rest.probe;
  View view(Column({}, std::move(top.element), Grow(std::move(rest.element))));
  TestWindow window(std::move(view.element));
  window.Paint(200, 100);
  CHECK(grown.bounds().height == 70);
  Wheel(window, 1000);
  CHECK(view.offset() == 0);
  window.Paint(200, 60);
  CHECK(grown.bounds().height == 50);
  Wheel(window, 1000);
  CHECK(view.offset() == 20);
  window.Paint(200, 100);
  CHECK(grown.bounds().height == 70);
  CHECK(view.offset() == 0);
}

TEST_CASE(
  "a page that ends in a list scrolls after the list, and brings a row with the focus into view") {
  Log log;
  std::vector<int> items(20);
  std::iota(items.begin(), items.end(), 0);
  std::unique_ptr<Widget> made =
    ListView(
      items, [](int item) { return item; },
      [&log](const Signal<int>& item) {
        return Element(std::make_unique<Control>(&log, std::to_string(item.Peek())));
      })
      .Take();
  const Widget& list = *made;
  View page(Column({}, Probed(10, 60).element, Grow(Element(std::move(made)))));
  TestWindow window(std::move(page.element));
  window.root.OnFocusChange(true);
  window.Paint(200, 500);
  CHECK(list.bounds().height == 440);
  window.Paint(200, 100);
  REQUIRE(list.bounds().height == style::kListHeight);
  SUBCASE("the wheel") {
    Wheel(window, 1000, 80);
    CHECK(list.scroll_offset().y > 0);
    CHECK(page.offset() == 0);
    window.host.now += std::chrono::seconds(2);
    window.Paint(200, 100);
    Wheel(window, 1000, 80);
    CHECK(page.offset() == 60 + style::kListHeight - 100);
  }
  SUBCASE("Tab") {
    for (int i = 0; i < 9; ++i) {
      Down(window, Key::kTab);
      window.Paint(200, 100);
    }
    CHECK(page.offset() > 0);
  }
}

TEST_CASE("a ScrollHandle tells and sets how far a Scroll is") {
  const ScrollHandle handle;
  const Signal<float> height{1000};
  handle.ScrollTo({.y = 200});  // Before it is there.
  TestWindow window(Scroll(Box({.width = 500, .height = height}, Text("a")),
                           {.horizontal = true, .handle = handle}));
  window.Paint();
  CHECK(handle.position() == Point{.y = 200});
  window.root.OnScroll({.position = {5, 5}, .delta = {.x = 10, .y = 20}});
  CHECK(handle.position() == Point{.x = 10, .y = 220});
  // The same place again, after it was left.
  handle.ScrollTo({.y = 200});
  window.Paint();
  CHECK(handle.position() == Point{.y = 200});
  // Together with a content that is only now that high.
  handle.ScrollTo({.x = 5000, .y = 1500});
  height.set(2000);
  window.Paint();
  CHECK(handle.position() == Point{.x = 300, .y = 1500});
  handle.ScrollTo({.x = std::nanf(""), .y = 1000});
  window.Paint();
  CHECK(handle.position() == Point{.x = 300, .y = 1000});
  height.set(50);
  window.Paint();
  CHECK(handle.position() == Point{.x = 300});
}

}  // namespace
}  // namespace mimikit
