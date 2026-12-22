#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

TEST_CASE("a column places its children below each other with gaps and padding") {
  Box a(10, 20);
  Box b(30, 5);
  const Probe* first = a.probe;
  const Probe* second = b.probe;
  TestWindow window(Column({.gap = 4, .padding = 8}, std::move(a.element), std::move(b.element)));
  window.Paint();
  CHECK(first->bounds() == Rect{8, 8, 184, 20});
  CHECK(second->bounds() == Rect{8, 32, 184, 5});
}

TEST_CASE("a row places its children beside each other") {
  Box a(10, 20);
  Box b(30, 5);
  const Probe* first = a.probe;
  const Probe* second = b.probe;
  TestWindow window(Row({.gap = 4, .padding = 8}, std::move(a.element), std::move(b.element)));
  window.Paint();
  CHECK(first->bounds() == Rect{8, 8, 10, 84});
  CHECK(second->bounds() == Rect{22, 8, 30, 84});
}

TEST_CASE("align places children across a column and a row") {
  const auto place = [](Align align, bool row) {
    Box box(10, 20);
    const Probe* probe = box.probe;
    const FlexOptions options{.padding = 5, .align = align};
    TestWindow window(row ? Row(options, std::move(box.element))
                          : Column(options, std::move(box.element)));
    window.Paint();
    return probe->bounds();
  };
  CHECK(place(Align::kStart, false) == Rect{5, 5, 10, 20});
  CHECK(place(Align::kCenter, false) == Rect{95, 5, 10, 20});
  CHECK(place(Align::kEnd, false) == Rect{185, 5, 10, 20});
  CHECK(place(Align::kStretch, false) == Rect{5, 5, 190, 20});
  CHECK(place(Align::kStart, true) == Rect{5, 5, 10, 20});
  CHECK(place(Align::kCenter, true) == Rect{5, 40, 10, 20});
  CHECK(place(Align::kEnd, true) == Rect{5, 75, 10, 20});
  CHECK(place(Align::kStretch, true) == Rect{5, 5, 10, 90});
}

TEST_CASE("justify places children along a column") {
  const auto top = [](Justify justify) {
    Box a(10, 20);
    Box b(10, 20);
    const Probe* first = a.probe;
    TestWindow window(
      Column({.gap = 10, .justify = justify}, std::move(a.element), std::move(b.element)));
    window.Paint();
    return first->bounds().y;
  };
  CHECK(top(Justify::kStart) == 0);
  CHECK(top(Justify::kCenter) == 25);
  CHECK(top(Justify::kEnd) == 50);
}

TEST_CASE("growing children share what the others leave, by their factors") {
  Box fixed(10, 20);
  Box one(10, 500);
  Box three(10, 1);
  const Probe* small = one.probe;
  const Probe* large = three.probe;
  TestWindow window(Column({.gap = 5}, std::move(fixed.element), Grow(std::move(one.element)),
                           Grow(std::move(three.element), 3)));
  window.Paint();
  CHECK(small->bounds() == Rect{0, 25, 200, 17.5F});
  CHECK(large->bounds() == Rect{0, 47.5F, 200, 52.5F});
}

TEST_CASE("a factor of 0 does not grow") {
  Box box(10, 20);
  const Probe* probe = box.probe;
  TestWindow window(Column({}, Grow(std::move(box.element), 0)));
  window.Paint();
  CHECK(probe->bounds().height == 20);
}

TEST_CASE("without a bound, the length leaves every growing child what it needs") {
  Box a(10, 10);
  Box b(10, 30);
  const Probe* first = a.probe;
  const Probe* second = b.probe;
  Box below(10, 5);
  const Probe* last = below.probe;
  // The inner column is as high as it likes, so it is arranged at what it reported.
  TestWindow window(Column({},
                           Column({}, Grow(std::move(a.element)), Grow(std::move(b.element), 2)),
                           std::move(below.element)));
  window.Paint();
  CHECK(first->bounds() == Rect{0, 0, 200, 15});
  CHECK(second->bounds() == Rect{0, 15, 200, 30});
  CHECK(last->bounds().y == 45);
}

TEST_CASE("children that do not fit overflow, and no size is negative") {
  Box a(10, 80);
  Box b(10, 80);
  Box grown(10, 10);
  const Probe* second = b.probe;
  const Probe* rest = grown.probe;
  TestWindow window(Column({.padding = 4, .justify = Justify::kEnd}, std::move(a.element),
                           std::move(b.element), Grow(std::move(grown.element))));
  window.Paint();
  CHECK(second->bounds() == Rect{4, 84, 192, 80});
  CHECK(rest->bounds() == Rect{4, 164, 192, 0});
}

TEST_CASE("a row gives a child at most what is left") {
  Box a(150, 10);
  Box b(150, 10);
  Box c(150, 10);
  const Probe* second = b.probe;
  const Probe* third = c.probe;
  TestWindow window(Row({}, std::move(a.element), std::move(b.element), std::move(c.element)));
  window.Paint();
  CHECK(second->bounds() == Rect{150, 0, 50, 100});
  CHECK(third->bounds() == Rect{200, 0, 0, 100});
}

TEST_CASE("nested rows and columns") {
  Box side(20, 10);
  Box main(10, 10);
  Box bottom(10, 30);
  const Probe* left = side.probe;
  const Probe* right = main.probe;
  const Probe* last = bottom.probe;
  TestWindow window(Column(
    {.gap = 2}, Grow(Row({.gap = 2}, std::move(side.element), Grow(std::move(main.element)))),
    std::move(bottom.element)));
  window.Paint();
  CHECK(left->bounds() == Rect{0, 0, 20, 68});
  CHECK(right->bounds() == Rect{22, 0, 178, 68});
  CHECK(last->bounds() == Rect{0, 70, 200, 30});
}

TEST_CASE("text wraps to the width of its column") {
  const std::string text = "Ti\u1EBFng Vi\u1EC7t c\u00F3 d\u1EA5u";
  for (const Align align : {Align::kStretch, Align::kStart, Align::kEnd}) {
    CAPTURE(static_cast<int>(align));
    Box marker(1, 1);
    const Probe* probe = marker.probe;
    TestWindow window(Column({.align = align}, Text(text), std::move(marker.element)));
    const Frame frame = window.Paint(60);
    CHECK(probe->bounds().y == doctest::Approx(TextSize(text, 60).height));
    CHECK(Runs(frame).size() == TextSize(text, 60).height / TextSize("a").height);
  }
}

TEST_CASE("text in a row wraps to the width that is left") {
  const std::string text = "one two three four";
  Box first(150, 1);
  Box text_box(Text(text));
  const Probe* probe = text_box.probe;
  TestWindow window(
    Row({.align = Align::kStart}, std::move(first.element), std::move(text_box.element)));
  window.Paint();
  CHECK(probe->bounds().x == 150);
  CHECK(probe->bounds().width == doctest::Approx(TextSize(text, 50).width));
  CHECK(probe->bounds().height == doctest::Approx(TextSize(text, 50).height));
}

TEST_CASE("a growing text in a row takes the rest") {
  Box first(150, 1);
  Box text_box(Text("one two three four"));
  const Probe* probe = text_box.probe;
  TestWindow window(Row({}, std::move(first.element), Grow(std::move(text_box.element))));
  window.Paint();
  CHECK(probe->bounds() == Rect{150, 0, 50, 100});
}

TEST_CASE("text measured again in another width but left in its place keeps its lines") {
  const Signal<std::string> first("a");
  // The first text only changes how much width is left; right-to-left text is aligned to it.
  TestWindow window(Row({.justify = Justify::kEnd}, Text(first), Text("\u0628\u062A")));
  const Point before = Runs(window.Paint())[1].origin;
  first.set("aaaa");
  const Point after = Runs(window.Paint())[1].origin;
  CHECK(after.x == doctest::Approx(before.x));
}

TEST_CASE("a window without a size is laid out and painted") {
  Box box(10, 10);
  const Probe* probe = box.probe;
  TestWindow window(Column({.gap = 4, .padding = 8}, Text("ab"), Grow(std::move(box.element))));
  window.Paint(0, 0);
  CHECK(probe->bounds().width == 0);
  CHECK(probe->bounds().height == 0);
  TestWindow empty(Row({}));
  CHECK(empty.Paint(0, 0).items.empty());
}

TEST_CASE("an unchanged tree is not laid out again") {
  Box box(10, 10);
  const Probe* probe = box.probe;
  TestWindow window(Column({}, std::move(box.element)));
  window.Paint();
  const int measures = probe->measures();
  window.Paint();
  window.Paint();
  CHECK(probe->measures() == measures);
  CHECK(probe->arranges() == 1);
  CHECK(window.host.invalidations == 0);
}

TEST_CASE("a changed text lays out only what it must") {
  const Signal<std::string> name("a");
  Box label(Text(name));
  Box sibling(10, 10);
  const Probe* above = label.probe;
  const Probe* other = sibling.probe;
  TestWindow window(Column({}, std::move(label.element), std::move(sibling.element)));
  window.Paint();
  const int measured = above->measures();
  const int sibling_measured = other->measures();
  const int sibling_arranged = other->arranges();

  name.set("b");
  CHECK(window.host.invalidations == 1);
  name.set("c");
  CHECK(window.host.invalidations == 1);
  window.Paint();
  CHECK(above->measures() == measured + 1);
  CHECK(other->measures() == sibling_measured);
  // It did not move.
  CHECK(other->arranges() == sibling_arranged);
  CHECK(window.fonts.matches == 2);

  name.set("c\nd");
  CHECK(window.host.invalidations == 2);
  window.Paint();
  CHECK(other->measures() == sibling_measured);
  CHECK(other->arranges() == sibling_arranged + 1);
  CHECK(other->bounds().y == doctest::Approx(TextSize("c\nd").height));
}

TEST_CASE("an equal value changes nothing") {
  const Signal<std::string> name("a");
  const Signal<int> number(1);
  TestWindow window(
    Column({}, Text(name), Text([number] { return std::to_string(number.get() / 10); }),
           Text("b", {.color = [number] { return number.get() > 5 ? kRed : Color{}; }})));
  window.Paint();
  name.set("a");
  number.set(2);
  CHECK(window.host.invalidations == 0);
}

TEST_CASE("a new color only paints") {
  const Signal<Color> color(Color{});
  Box label(Text("a", {.color = color}));
  const Probe* probe = label.probe;
  TestWindow window(Column({}, std::move(label.element)));
  CHECK(Runs(window.Paint())[0].color == Color{});
  const int measures = probe->measures();
  const int matches = window.fonts.matches;

  color.set(kRed);
  CHECK(window.host.invalidations == 1);
  CHECK(Runs(window.Paint())[0].color == kRed);
  CHECK(probe->measures() == measures);
  CHECK(probe->arranges() == 1);
  CHECK(window.fonts.matches == matches);
}

TEST_CASE("text takes its size, weight and color from the options or the style") {
  TestWindow window(Column({}, Text("a"), Text("a", {.size = 30, .weight = 700, .color = kRed})));
  const std::vector<GlyphRun> runs = Runs(window.Paint());
  REQUIRE(runs.size() == 2);
  CHECK(runs[0].size == style::kTextSize);
  CHECK(runs[0].color == kLightTheme.text);
  CHECK(runs[1].size == 30);
  CHECK(runs[1].color == kRed);
  CHECK(runs[0].font != runs[1].font);
}

TEST_CASE("destroying the tree unsubscribes it") {
  const auto held = std::make_shared<int>(0);
  const Signal<int> number(1);
  int reads = 0;
  {
    const Element element = Text([number, held, &reads] {
      ++reads;
      return std::to_string(number.get());
    });
    number.set(2);
    CHECK(reads == 2);
    CHECK(held.use_count() == 2);
  }
  number.set(3);
  CHECK(reads == 2);
  CHECK(held.use_count() == 1);
}

TEST_CASE("text that cannot be shaped is reported once and not drawn") {
  const Signal<std::string> name("a");
  TestWindow window(Column({}, Text(name), Text("b")), true);
  CHECK(Runs(window.Paint()).empty());
  name.set("c");
  CHECK(Runs(window.Paint()).empty());
  CHECK(window.host.errors == std::vector<std::string>{"no fonts"});
}

TEST_CASE("text with a line limit is cut again in a new width, but not shaped again") {
  const std::string text = "one two three four five six";
  TestWindow window(Column({}, Text(text, {.max_lines = 1})));
  const std::vector<GlyphRun> narrow = Runs(window.Paint(60));
  REQUIRE(narrow.size() == 2);  // The text and the ellipsis.
  const int matches = window.fonts.matches;
  const std::vector<GlyphRun> wide = Runs(window.Paint(100));
  REQUIRE(wide.size() == 2);
  CHECK(wide[0].glyphs.size() > narrow[0].glyphs.size());
  CHECK(window.fonts.matches == matches);
  CHECK(Runs(window.Paint(400)).size() == 1);
}

TEST_CASE("the window gets the background of the style") {
  TestWindow window(Text(""));
  CHECK(window.Paint().background == kLightTheme.background);
}

TEST_CASE("rectangles are on physical pixels, and text is not moved") {
  Box a(10, 10);
  Box b(10, 10);
  TestWindow window(Column({.padding = 1}, std::move(a.element), std::move(b.element), Text("a")));
  const Frame frame = window.Paint(200, 100, 1.25F);
  const auto& first = std::get<RoundedRect>(frame.items.at(0)).rect;
  const auto& second = std::get<RoundedRect>(frame.items.at(1)).rect;
  CHECK(first.x == doctest::Approx(1 / 1.25F));
  CHECK(first.y == doctest::Approx(1 / 1.25F));
  CHECK(first.height == doctest::Approx((14 - 1) / 1.25F));
  CHECK(second.y == doctest::Approx(first.y + first.height));
  CHECK(Runs(frame).at(0).origin.x == 1);
}

TEST_CASE("widgets have ids and roles") {
  Box box;
  const Element text = Text("a");
  const std::unique_ptr<Widget> column = Column({}, std::move(box.element), Text("b")).Take();
  CHECK(column->role() == Role::kGroup);
  CHECK(column->children()[1]->role() == Role::kText);
  CHECK(column->children()[0]->id() != column->children()[1]->id());
  CHECK(column->children()[0]->parent() == column.get());
}

TEST_CASE("the example of the design document builds, as far as its widgets exist") {
  const Signal<std::string> name("");
  TestWindow window(
    Column({.gap = 12, .padding = 16}, Text([name] { return "Xin ch\u00E0o, " + name.get(); })));
  CHECK(!Runs(window.Paint(480, 320)).empty());
}

}  // namespace
}  // namespace mimikit
