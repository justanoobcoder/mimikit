#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "test_fonts.hpp"
#include "ui/share.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

TEST_CASE("a column places its children below each other with gaps and padding") {
  Probed a(10, 20);
  Probed b(30, 5);
  const Probe* first = a.probe;
  const Probe* second = b.probe;
  TestWindow window(Column({.gap = 4, .padding = 8}, std::move(a.element), std::move(b.element)));
  window.Paint();
  CHECK(first->bounds() == Rect{8, 8, 184, 20});
  CHECK(second->bounds() == Rect{8, 32, 184, 5});
}

TEST_CASE("a row places its children beside each other") {
  Probed a(10, 20);
  Probed b(30, 5);
  const Probe* first = a.probe;
  const Probe* second = b.probe;
  TestWindow window(Row({.gap = 4, .padding = 8}, std::move(a.element), std::move(b.element)));
  window.Paint();
  CHECK(first->bounds() == Rect{8, 8, 10, 84});
  CHECK(second->bounds() == Rect{22, 8, 30, 84});
}

TEST_CASE("align places children across a column and a row") {
  const auto place = [](Align align, bool row) {
    Probed box(10, 20);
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
    Probed a(10, 20);
    Probed b(10, 20);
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
  Probed fixed(10, 20);
  Probed one(10, 500);
  Probed three(10, 1);
  const Probe* small = one.probe;
  const Probe* large = three.probe;
  TestWindow window(Column({.gap = 5}, std::move(fixed.element), Grow(std::move(one.element)),
                           Grow(std::move(three.element), 3)));
  window.Paint();
  CHECK(small->bounds() == Rect{0, 25, 200, 17.5F});
  CHECK(large->bounds() == Rect{0, 47.5F, 200, 52.5F});
}

TEST_CASE("a factor of 0 does not grow") {
  Probed box(10, 20);
  const Probe* probe = box.probe;
  TestWindow window(Column({}, Grow(std::move(box.element), 0)));
  window.Paint();
  CHECK(probe->bounds().height == 20);
}

TEST_CASE("without a bound, the length leaves every growing child what it needs") {
  Probed a(10, 10);
  Probed b(10, 30);
  const Probe* first = a.probe;
  const Probe* second = b.probe;
  Probed below(10, 5);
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
  Probed a(10, 80);
  Probed b(10, 80);
  Probed grown(10, 10);
  const Probe* second = b.probe;
  const Probe* rest = grown.probe;
  TestWindow window(Column({.padding = 4, .justify = Justify::kEnd}, std::move(a.element),
                           std::move(b.element), Grow(std::move(grown.element))));
  window.Paint();
  CHECK(second->bounds() == Rect{4, 84, 192, 80});
  CHECK(rest->bounds() == Rect{4, 164, 192, 0});
}

TEST_CASE("children that cannot shrink reach past the end of their row") {
  Probed a(150, 10);
  Probed b(150, 10);
  Probed c(150, 10);
  const Probe* second = b.probe;
  const Probe* third = c.probe;
  TestWindow window(Row({}, std::move(a.element), std::move(b.element), std::move(c.element)));
  window.Paint();
  CHECK(second->bounds() == Rect{150, 0, 150, 100});
  CHECK(third->bounds() == Rect{300, 0, 150, 100});
}

TEST_CASE("containers take children that are made at run time") {
  std::vector<Probe*> probes;
  const auto make = [&probes] {
    std::vector<Element> list;
    for (int i = 0; i < 2; ++i) {
      Probed probed(10, 20);
      probes.push_back(probed.probe);
      list.push_back(std::move(probed.element));
    }
    return list;
  };
  Element column = Column({}, make());
  Element row = Row({}, make());
  Element stack = Stack({.horizontal = Align::kStart}, make());
  TestWindow window(
    Column({.align = Align::kStart}, std::move(column), std::move(row), std::move(stack)));
  window.Paint();
  REQUIRE(probes.size() == 6);
  CHECK(probes[1]->bounds() == Rect{0, 20, 10, 20});
  CHECK(probes[3]->bounds() == Rect{10, 40, 10, 20});
  CHECK(probes[5]->bounds() == Rect{0, 60, 10, 20});
}

TEST_CASE("a part of the width of a column") {
  const auto place = [](Align align, float percent, float width = 10) {
    Probed box(width, 20);
    const Probe* probe = box.probe;
    TestWindow window(
      Column({.padding = 10, .align = align}, Percent(std::move(box.element), percent)));
    window.Paint();
    return probe->bounds();
  };
  CHECK(place(Align::kStretch, 50) == Rect{10, 10, 90, 20});
  CHECK(place(Align::kCenter, 50) == Rect{55, 10, 90, 20});
  CHECK(place(Align::kEnd, 50) == Rect{100, 10, 90, 20});
  CHECK(place(Align::kCenter, 100) == Rect{10, 10, 180, 20});
  // No narrower than it can be.
  CHECK(place(Align::kStart, 10, 50) == Rect{10, 10, 50, 20});
}

TEST_CASE("parts of a row leave out its gaps, and give way when it is too narrow") {
  Probed a(10, 20);
  Probed b(10, 20);
  Probed c(40, 20);
  const Probe* first = a.probe;
  const Probe* second = b.probe;
  const Probe* third = c.probe;
  SUBCASE("two halves fit") {
    TestWindow window(
      Row({.gap = 20}, Percent(std::move(a.element), 50), Percent(std::move(b.element), 50)));
    window.Paint();
    CHECK(first->bounds() == Rect{0, 0, 90, 100});
    CHECK(second->bounds() == Rect{110, 0, 90, 100});
  }
  SUBCASE("beside one that keeps its width") {
    TestWindow window(Row({}, Percent(std::move(a.element), 50), Percent(std::move(b.element), 50),
                          std::move(c.element)));
    window.Paint();
    CHECK(first->bounds() == Rect{0, 0, 80, 100});
    CHECK(second->bounds() == Rect{80, 0, 80, 100});
    CHECK(third->bounds() == Rect{160, 0, 40, 100});
  }
  SUBCASE("a growing child gets the rest") {
    TestWindow window(
      Row({}, Percent(std::move(a.element), 25), Grow(std::move(b.element)), std::move(c.element)));
    window.Paint();
    CHECK(first->bounds() == Rect{0, 0, 50, 100});
    CHECK(second->bounds() == Rect{50, 0, 110, 100});
  }
  SUBCASE("a child that grows in a row does only that") {
    TestWindow window(Row({}, Grow(Percent(std::move(a.element), 25)), std::move(c.element)));
    window.Paint();
    CHECK(first->bounds() == Rect{0, 0, 160, 100});
  }
}

TEST_CASE("a part in a stack, and in containers in each other") {
  Probed a(10, 20);
  const Probe* probe = a.probe;
  SUBCASE("in a stack") {
    TestWindow window(Stack({.vertical = Align::kEnd}, Percent(std::move(a.element), 50)));
    window.Paint();
    CHECK(probe->bounds() == Rect{0, 80, 100, 20});
  }
  SUBCASE("in a centered stack") {
    TestWindow window(Stack({.horizontal = Align::kCenter}, Percent(std::move(a.element), 50)));
    window.Paint();
    CHECK(probe->bounds() == Rect{50, 0, 100, 100});
  }
  SUBCASE("in a column in a row, which takes the room it is offered") {
    TestWindow window(Row({}, Column({}, Percent(std::move(a.element), 50))));
    window.Paint();
    CHECK(probe->bounds() == Rect{0, 0, 100, 20});
  }
  SUBCASE("without a width to take it of") {
    TestWindow window(Scroll(Column({}, Percent(std::move(a.element), 50)), {.horizontal = true}));
    window.Paint();
    // The Scroll gives its child at least its own width.
    CHECK(probe->bounds() == Rect{0, 0, 100, 20});
  }
  SUBCASE("around a widget that is no box, through a tooltip") {
    TestWindow window(Column({}, Tooltip(Percent(std::move(a.element), 50), "tip")));
    window.Paint();
    CHECK(probe->bounds() == Rect{0, 0, 100, 20});
  }
}

TEST_CASE("the height of a part is that of its text in its width") {
  const std::string words = "one two three four five six";
  Probed below(5, 5);
  const Probe* after = below.probe;
  TestWindow window(Column({}, Percent(Text(words), 40), std::move(below.element)));
  window.Paint();
  CHECK(after->bounds().y == TextSize(words, 80).height);
}

TEST_CASE("nested rows and columns") {
  Probed side(20, 10);
  Probed main(10, 10);
  Probed bottom(10, 30);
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
    Probed marker(1, 1);
    const Probe* probe = marker.probe;
    TestWindow window(Column({.align = align}, Text(text), std::move(marker.element)));
    const Frame frame = window.Paint(60);
    CHECK(probe->bounds().y == doctest::Approx(TextSize(text, 60).height));
    CHECK(Runs(frame).size() == TextSize(text, 60).height / TextSize("a").height);
  }
}

TEST_CASE("text in a row wraps to the width that is left") {
  const std::string text = "one two three four";
  Probed first(150, 1);
  Probed text_box(Text(text));
  const Probe* probe = text_box.probe;
  TestWindow window(
    Row({.align = Align::kStart}, std::move(first.element), std::move(text_box.element)));
  window.Paint();
  CHECK(probe->bounds().x == 150);
  CHECK(probe->bounds().width == 50);
  CHECK(probe->bounds().height == doctest::Approx(TextSize(text, 50).height));
}

TEST_CASE("a growing text in a row takes the rest") {
  Probed first(150, 1);
  Probed text_box(Text("one two three four"));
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
  Probed box(10, 10);
  const Probe* probe = box.probe;
  TestWindow window(Column({.gap = 4, .padding = 8}, Text("ab"), Grow(std::move(box.element))));
  window.Paint(0, 0);
  CHECK(probe->bounds().width == 0);
  CHECK(probe->bounds().height == 0);
  TestWindow empty(Row({}));
  CHECK(empty.Paint(0, 0).items.empty());
}

// A text that can shrink to its longest word, "seven", and its width on one line.
constexpr const char* kLong = "one two three four five six seven eight";

TEST_CASE("text in a row gives a button after it its room") {
  Probed text_box(Text(kLong));
  Probed button(60, 10);
  const Probe* text = text_box.probe;
  const Probe* after = button.probe;
  TestWindow window(Row({.gap = 4, .align = Align::kStart}, std::move(text_box.element),
                        std::move(button.element)));
  window.Paint();
  CHECK(text->bounds().width == doctest::Approx(136));
  CHECK(text->bounds().height == doctest::Approx(TextSize(kLong, 136).height));
  CHECK(after->bounds() == Rect{140, 0, 60, 10});
}

TEST_CASE("children of a row shrink by what each can give up") {
  // The first can give up all but "mmm", the second nothing, the third half as much as the first.
  const std::string first = "mmm mmm mmm mmm mmm";
  const std::string third = "mmm mmm mmm";
  const float word = TextSize("mmm").width;
  const float one = TextSize(first).width;
  const float two = TextSize(third).width;
  Probed a{Text(first)};
  Probed b(30, 10);
  Probed c{Text(third)};
  const Probe* left = a.probe;
  const Probe* middle = b.probe;
  const Probe* right = c.probe;
  TestWindow window(Row({}, std::move(a.element), std::move(b.element), std::move(c.element)));
  window.Paint(300);
  const float part = (one + two + 30 - 300) / (one + two - (2 * word));
  CHECK(left->bounds().width == doctest::Approx(one - ((one - word) * part)));
  CHECK(middle->bounds().width == 30);
  CHECK(right->bounds().width == doctest::Approx(two - ((two - word) * part)));
  CHECK(right->bounds().x + right->bounds().width == doctest::Approx(300));
}

TEST_CASE("a row whose smallest widths do not fit reaches past its end") {
  Probed a{Text("mmmmmmmm mm")};
  Probed b(150, 10);
  const Probe* text = a.probe;
  const Probe* after = b.probe;
  TestWindow window(Row({}, std::move(a.element), std::move(b.element)));
  window.Paint();
  CHECK(text->bounds().width == doctest::Approx(TextSize("mmmmmmmm").width));
  CHECK(after->bounds().x == doctest::Approx(text->bounds().width));
  CHECK(after->bounds().width == 150);
}

TEST_CASE("rows, columns, If and For in a row shrink to what is in them") {
  const Signal<bool> shown(true);
  Probed button(40, 10);
  Probed nested(Row({.gap = 2, .padding = 3}, Text(kLong), std::move(button.element)));
  Probed column(Column({.padding = 5}, Text(kLong), Text("a")));
  Probed label{Text(kLong)};
  const Probe* row = nested.probe;
  const Probe* stack = column.probe;
  const Probe* inner = label.probe;
  const float word = TextSize("seven").width;
  TestWindow window(Row({.gap = 4}, std::move(nested.element), std::move(column.element),
                        If(shown, [&label] { return std::move(label.element); }),
                        For(
                          std::vector<int>{1}, [](int i) { return i; },
                          [](const Signal<int>&) { return Text("end"); })));
  const float end = TextSize("end").width;
  window.Paint(400);
  CHECK(row->bounds().width >= word + 2 + 40 + 6);
  CHECK(stack->bounds().width >= word + 10);
  CHECK(inner->bounds().width >= word);
  CHECK(inner->bounds().x + inner->bounds().width + 4 + end <= 400.1F);

  // Without room, each is at its smallest.
  window.Paint(20);
  CHECK(row->bounds().width == doctest::Approx(word + 2 + 40 + 6));
  CHECK(stack->bounds().width == doctest::Approx(word + 10));
  CHECK(inner->bounds().width == doctest::Approx(word));
}

TEST_CASE("a text with a line limit shrinks to its ellipsis") {
  Probed a{Text(kLong, {.max_lines = 1})};
  Probed b(190, 10);
  const Probe* text = a.probe;
  const Probe* after = b.probe;
  TestWindow window(Row({}, std::move(a.element), std::move(b.element)));
  window.Paint();
  CHECK(text->bounds().width == doctest::Approx(TextSize("\u2026").width));
  CHECK(after->bounds().width == 190);
}

TEST_CASE("a growing child of a row is not narrower than its smallest width") {
  Probed long_word(Text("mmmmmmmm"));
  Probed other(10, 10);
  Probed button(100, 10);
  const Probe* first = long_word.probe;
  const Probe* second = other.probe;
  const Probe* last = button.probe;
  const float word = TextSize("mmmmmmmm").width;
  TestWindow window(Row({}, Grow(std::move(long_word.element)), Grow(std::move(other.element)),
                        std::move(button.element)));
  window.Paint(word + 140);
  // The first would get half of what is left, which is less than its word.
  CHECK(first->bounds().width == doctest::Approx(word));
  CHECK(second->bounds().width == doctest::Approx(40));
  CHECK(last->bounds().width == 100);

  // The others shrink for it, and here there is nothing to shrink.
  window.Paint(100);
  CHECK(first->bounds().width == doctest::Approx(word));
  CHECK(second->bounds().width == 10);
  CHECK(last->bounds().x == doctest::Approx(word + 10));
}

TEST_CASE("the height of a row that shrinks is that of its arranged text") {
  for (const Align align : {Align::kStretch, Align::kStart}) {
    CAPTURE(static_cast<int>(align));
    Probed texts(Row({.align = Align::kStart}, Text(kLong), Text(kLong), Text("a")));
    Probed after(10, 10);
    const Probe* first = texts.probe;
    const Probe* next = after.probe;
    TestWindow window(Column({.align = align}, std::move(texts.element), std::move(after.element)));
    window.Paint(150);
    float lowest = 0;
    for (const std::unique_ptr<Widget>& child : first->children()[0]->children()) {
      lowest = std::max(lowest, child->bounds().height);
    }
    CHECK(first->bounds().height == doctest::Approx(lowest));
    CHECK(next->bounds().y == doctest::Approx(lowest));
  }
}

TEST_CASE("a row without a bound shrinks nothing") {
  Probed a{Text(kLong)};
  const Probe* text = a.probe;
  // The inner row is measured without a bound by the outer one, which it fits in.
  TestWindow window(Row({}, Row({}, std::move(a.element), Text("b"))));
  window.Paint(1000);
  CHECK(text->bounds().width == doctest::Approx(TextSize(kLong).width));
}

TEST_CASE("a row that fits measures each child once, and new widths shape nothing again") {
  Probed a(10, 10);
  Probed b(20, 10);
  const Probe* first = a.probe;
  const Probe* second = b.probe;
  TestWindow window(Row({}, std::move(a.element), std::move(b.element), Text(kLong), Text("x")));
  window.Paint(600);
  // In Root's arrange: the children are measured with the size of the row.
  CHECK(first->measures() == 1);
  CHECK(second->measures() == 1);
  const int matches = window.fonts.matches;
  window.Paint(200);
  window.Paint(90);
  window.Paint(600);
  CHECK(window.fonts.matches == matches);
}

TEST_CASE("the smallest widths of the widgets") {
  Shaper shaper(TestFonts());
  LayoutContext context{.shaper = shaper};
  const auto smallest = [&context](Element element) {
    return std::move(element).Take()->MinWidth(context);
  };
  const float word = smallest(Text(kLong));
  CHECK(word == doctest::Approx(TextSize("seven").width));
  CHECK(smallest(TextField({})) == style::kFieldMinWidth);
  CHECK(smallest(Select({})) == style::kFieldMinWidth);
  CHECK(smallest(ListView(
          std::vector<int>{1}, [](int i) { return i; },
          [](const Signal<int>&) { return Text("a"); })) == 0);
  CHECK(smallest(Scroll(Text(kLong))) == word);
  CHECK(smallest(ContextMenu(Text(kLong), [] { return std::vector<MenuItem>(); })) == word);
  const float box = smallest(Checkbox({}));
  CHECK(smallest(Checkbox({.label = kLong})) ==
        doctest::Approx(box + style::kToggleLabelGap + word));
  CHECK(smallest(Button({.label = kLong})) > TextSize(kLong).width);
}

TEST_CASE("a list in a row takes what the others leave") {
  for (const bool first : {true, false}) {
    CAPTURE(first);
    Probed other(40, 10);
    Probed view(ListView(
      std::vector<int>{1}, [](int i) { return i; }, [](const Signal<int>&) { return Text("a"); }));
    const Probe* probe = view.probe;
    TestWindow window(first ? Row({}, std::move(view.element), std::move(other.element))
                            : Row({}, std::move(other.element), std::move(view.element)));
    window.Paint(600);
    CHECK(probe->bounds().width == 560);
  }
}

TEST_CASE("an unchanged tree is not laid out again") {
  Probed box(10, 10);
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
  Probed label(Text(name));
  Probed sibling(10, 10);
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
  Probed label(Text("a", {.color = color}));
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
  Probed a(10, 10);
  Probed b(10, 10);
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
  Probed box;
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

TEST_CASE("a text is shown in the family it asks for, and else in the default one") {
  const auto file = [](const std::string& text, const std::string& family) {
    TestWindow window(Text(text, {.family = family}));
    const std::vector<GlyphRun> runs = Runs(window.Paint());
    REQUIRE(runs.size() == 1);
    return std::filesystem::path(runs[0].font->options().name).filename().string();
  };
  CHECK(file("Nguyễn", "") == "DejaVuSans.ttf");
  CHECK(file("Nguyễn", "Inter") == "Inter.ttc");
  CHECK(file("Nguyễn", "no such family") == "DejaVuSans.ttf");
}

TEST_CASE("an italic text is shown in the italic of its family, if there is one") {
  const auto font = [](const std::string& family, bool italic) {
    TestWindow window(Text("Nguyễn", {.italic = italic, .family = family}));
    const std::vector<GlyphRun> runs = Runs(window.Paint());
    REQUIRE(runs.size() == 1);
    return runs[0].font;
  };
  const auto italic = font("Inter", true);
  CHECK(IsFile(italic, "Inter.ttc"));
  CHECK(italic->options().collection_index == 3);
  CHECK(font("Inter", false) != italic);
  // The tests have only the upright DejaVu Sans.
  CHECK(font("DejaVu Sans", true) == font("DejaVu Sans", false));
}

TEST_CASE("a small share is not lost beside a very large one that is held") {
  const Growing list[] = {{.factor = 1e8F, .max = 100}, {.factor = 1}};
  CHECK(Share(list, 500) == std::vector<float>{100, 400});
}

}  // namespace
}  // namespace mimikit
