#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "test_fonts.hpp"
#include "ui/root.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

constexpr Color kRed{.red = 1};

// A widget of a fixed size, or around one child, that counts what layout asks of it.
class Probe : public Widget {
 public:
  explicit Probe(Size size) : Widget(Role::kGroup), size_(size) {}
  explicit Probe(Element child) : Widget(Role::kGroup) { Append(std::move(child).Take()); }

  void Paint(Painter& painter) override {
    painter.DrawRect({.rect = bounds()});
    Widget::Paint(painter);
  }

  int measures() const { return measures_; }
  int arranges() const { return arranges_; }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    ++measures_;
    return children().empty() ? size_ : children()[0]->Measure(constraints, context);
  }

  void OnArrange(LayoutContext& context) override {
    ++arranges_;
    if (!children().empty()) {
      children()[0]->Arrange(bounds(), context);
    }
  }

 private:
  Size size_{};
  int measures_ = 0;
  int arranges_ = 0;
};

// A Probe for a tree that is being built, and a pointer to look at it later.
struct Box {
  explicit Box(float width = 0, float height = 0)
      : Box(std::make_unique<Probe>(Size{.width = width, .height = height})) {}
  explicit Box(Element child) : Box(std::make_unique<Probe>(std::move(child))) {}
  explicit Box(std::unique_ptr<Probe> widget) : probe(widget.get()), element(std::move(widget)) {}

  Probe* probe;
  Element element;
};

// Counts how often text is shaped: each preparation matches its font once.
class CountingProvider : public FontProvider {
 public:
  std::expected<std::shared_ptr<const FontFace>, Error> Match(const FontQuery& query) override {
    ++matches;
    if (broken) {
      return std::unexpected(Error{"no fonts"});
    }
    return TestFonts().Match(query);
  }

  std::shared_ptr<const FontFace> Fallback(const FontQuery& query, std::u32string_view code_points,
                                           bool emoji) override {
    return TestFonts().Fallback(query, code_points, emoji);
  }

  int matches = 0;
  bool broken = false;
};

// A window that shows `content`.
struct Window {
  explicit Window(Element content, bool broken = false)
      : root(
          shaper, std::move(content), [this] { ++invalidations; },
          [this](const Error& error) { errors.push_back(error.message); }) {
    fonts.broken = broken;
  }

  Frame Paint(float width = 200, float height = 100, float scale = 1) {
    Frame frame{.scale = scale};
    root.Paint({.width = width, .height = height}, frame);
    return frame;
  }

  CountingProvider fonts;
  Shaper shaper{fonts};
  int invalidations = 0;
  std::vector<std::string> errors;
  Root root;
};

std::vector<GlyphRun> Runs(const Frame& frame) {
  std::vector<GlyphRun> runs;
  for (const FrameItem& item : frame.items) {
    if (const auto* run = std::get_if<GlyphRun>(&item)) {
      runs.push_back(*run);
    }
  }
  return runs;
}

Size TextSize(const std::string& text, std::optional<float> width = std::nullopt) {
  Shaper shaper(TestFonts());
  const auto layout = TextLayout::Create(shaper, text, {.size = style::kTextSize}, width);
  REQUIRE(layout.has_value());
  return layout->size();
}

TEST_CASE("a column places its children below each other with gaps and padding") {
  Box a(10, 20);
  Box b(30, 5);
  const Probe* first = a.probe;
  const Probe* second = b.probe;
  Window window(Column({.gap = 4, .padding = 8}, std::move(a.element), std::move(b.element)));
  window.Paint();
  CHECK(first->bounds() == Rect{8, 8, 184, 20});
  CHECK(second->bounds() == Rect{8, 32, 184, 5});
}

TEST_CASE("a row places its children beside each other") {
  Box a(10, 20);
  Box b(30, 5);
  const Probe* first = a.probe;
  const Probe* second = b.probe;
  Window window(Row({.gap = 4, .padding = 8}, std::move(a.element), std::move(b.element)));
  window.Paint();
  CHECK(first->bounds() == Rect{8, 8, 10, 84});
  CHECK(second->bounds() == Rect{22, 8, 30, 84});
}

TEST_CASE("align places children across a column and a row") {
  const auto place = [](Align align, bool row) {
    Box box(10, 20);
    const Probe* probe = box.probe;
    const FlexOptions options{.padding = 5, .align = align};
    Window window(row ? Row(options, std::move(box.element))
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
    Window window(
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
  Window window(Column({.gap = 5}, std::move(fixed.element), Grow(std::move(one.element)),
                       Grow(std::move(three.element), 3)));
  window.Paint();
  CHECK(small->bounds() == Rect{0, 25, 200, 17.5F});
  CHECK(large->bounds() == Rect{0, 47.5F, 200, 52.5F});
}

TEST_CASE("a factor of 0 does not grow") {
  Box box(10, 20);
  const Probe* probe = box.probe;
  Window window(Column({}, Grow(std::move(box.element), 0)));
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
  Window window(Column({}, Column({}, Grow(std::move(a.element)), Grow(std::move(b.element), 2)),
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
  Window window(Column({.padding = 4, .justify = Justify::kEnd}, std::move(a.element),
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
  Window window(Row({}, std::move(a.element), std::move(b.element), std::move(c.element)));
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
  Window window(Column(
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
    Window window(Column({.align = align}, Text(text), std::move(marker.element)));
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
  Window window(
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
  Window window(Row({}, std::move(first.element), Grow(std::move(text_box.element))));
  window.Paint();
  CHECK(probe->bounds() == Rect{150, 0, 50, 100});
}

TEST_CASE("text measured again in another width but left in its place keeps its lines") {
  const Signal<std::string> first("a");
  // The first text only changes how much width is left; right-to-left text is aligned to it.
  Window window(Row({.justify = Justify::kEnd}, Text(first), Text("\u0628\u062A")));
  const Point before = Runs(window.Paint())[1].origin;
  first.set("aaaa");
  const Point after = Runs(window.Paint())[1].origin;
  CHECK(after.x == doctest::Approx(before.x));
}

TEST_CASE("a window without a size is laid out and painted") {
  Box box(10, 10);
  const Probe* probe = box.probe;
  Window window(Column({.gap = 4, .padding = 8}, Text("ab"), Grow(std::move(box.element))));
  window.Paint(0, 0);
  CHECK(probe->bounds().width == 0);
  CHECK(probe->bounds().height == 0);
  Window empty(Row({}));
  CHECK(empty.Paint(0, 0).items.empty());
}

TEST_CASE("an unchanged tree is not laid out again") {
  Box box(10, 10);
  const Probe* probe = box.probe;
  Window window(Column({}, std::move(box.element)));
  window.Paint();
  const int measures = probe->measures();
  window.Paint();
  window.Paint();
  CHECK(probe->measures() == measures);
  CHECK(probe->arranges() == 1);
  CHECK(window.invalidations == 0);
}

TEST_CASE("a changed text lays out only what it must") {
  const Signal<std::string> name("a");
  Box label(Text(name));
  Box sibling(10, 10);
  const Probe* above = label.probe;
  const Probe* other = sibling.probe;
  Window window(Column({}, std::move(label.element), std::move(sibling.element)));
  window.Paint();
  const int measured = above->measures();
  const int sibling_measured = other->measures();
  const int sibling_arranged = other->arranges();

  name.set("b");
  CHECK(window.invalidations == 1);
  name.set("c");
  CHECK(window.invalidations == 1);
  window.Paint();
  CHECK(above->measures() == measured + 1);
  CHECK(other->measures() == sibling_measured);
  // It did not move.
  CHECK(other->arranges() == sibling_arranged);
  CHECK(window.fonts.matches == 2);

  name.set("c\nd");
  CHECK(window.invalidations == 2);
  window.Paint();
  CHECK(other->measures() == sibling_measured);
  CHECK(other->arranges() == sibling_arranged + 1);
  CHECK(other->bounds().y == doctest::Approx(TextSize("c\nd").height));
}

TEST_CASE("an equal value changes nothing") {
  const Signal<std::string> name("a");
  const Signal<int> number(1);
  Window window(
    Column({}, Text(name), Text([number] { return std::to_string(number.get() / 10); }),
           Text("b", {.color = [number] { return number.get() > 5 ? kRed : Color{}; }})));
  window.Paint();
  name.set("a");
  number.set(2);
  CHECK(window.invalidations == 0);
}

TEST_CASE("a new color only paints") {
  const Signal<Color> color(Color{});
  Box label(Text("a", {.color = color}));
  const Probe* probe = label.probe;
  Window window(Column({}, std::move(label.element)));
  CHECK(Runs(window.Paint())[0].color == Color{});
  const int measures = probe->measures();
  const int matches = window.fonts.matches;

  color.set(kRed);
  CHECK(window.invalidations == 1);
  CHECK(Runs(window.Paint())[0].color == kRed);
  CHECK(probe->measures() == measures);
  CHECK(probe->arranges() == 1);
  CHECK(window.fonts.matches == matches);
}

TEST_CASE("text takes its size, weight and color from the options or the style") {
  Window window(Column({}, Text("a"), Text("a", {.size = 30, .weight = 700, .color = kRed})));
  const std::vector<GlyphRun> runs = Runs(window.Paint());
  REQUIRE(runs.size() == 2);
  CHECK(runs[0].size == style::kTextSize);
  CHECK(runs[0].color == style::kTextColor);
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
  Window window(Column({}, Text(name), Text("b")), true);
  CHECK(Runs(window.Paint()).empty());
  name.set("c");
  CHECK(Runs(window.Paint()).empty());
  CHECK(window.errors == std::vector<std::string>{"no fonts"});
}

TEST_CASE("the window gets the background of the style") {
  Window window(Text(""));
  CHECK(window.Paint().background == style::kBackground);
}

TEST_CASE("rectangles are on physical pixels, and text is not moved") {
  Box a(10, 10);
  Box b(10, 10);
  Window window(Column({.padding = 1}, std::move(a.element), std::move(b.element), Text("a")));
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
  Window window(
    Column({.gap = 12, .padding = 16}, Text([name] { return "Xin ch\u00E0o, " + name.get(); })));
  CHECK(!Runs(window.Paint(480, 320)).empty());
}

}  // namespace
}  // namespace mimikit
