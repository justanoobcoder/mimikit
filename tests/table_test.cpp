#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// Something with a smallest width, a wanted one and a height, in place of a text.
class Stretchy final : public Widget {
 public:
  Stretchy(float smallest, float wanted, float height)
      : Widget(Role::kGroup), smallest_(smallest), wanted_(wanted), height_(height) {}

  int measures = 0;

 protected:
  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& /*context*/) override {
    ++measures;
    return {.width = wanted_, .height = height_};
  }
  float OnMinWidth(LayoutContext& /*context*/) override { return smallest_; }

 private:
  float smallest_;
  float wanted_;
  float height_;
};

// Makes such widgets, and shows where they are.
class Cells {
 public:
  Element Make(float smallest, float wanted, float height = 10) {
    auto widget = std::make_unique<Stretchy>(smallest, wanted, height);
    list_.push_back(widget.get());
    return Element(std::move(widget));
  }
  const Rect& operator[](std::size_t i) const { return list_[i]->bounds(); }

 private:
  std::vector<const Stretchy*> list_;
};

TEST_CASE("the cells of a table line up in columns and rows") {
  Cells cells;
  std::vector<TableRow> rows;
  for (const Size size : {Size{30, 10}, Size{50, 20}}) {
    TableRow row;
    row.cells.emplace_back(cells.Make(10, size.width, size.height));
    row.cells.emplace_back(cells.Make(10, 80 - size.width, 15));
    rows.push_back(std::move(row));
  }
  Probed below(5, 5);
  const Probe* after = below.probe;
  TestWindow window(
    Column({}, Table({.column_gap = 4, .row_gap = 6}, std::move(rows)), std::move(below.element)));
  window.Paint();
  CHECK(cells[0] == Rect{0, 0, 50, 15});
  CHECK(cells[1] == Rect{54, 0, 50, 15});
  CHECK(cells[2] == Rect{0, 21, 50, 20});
  CHECK(cells[3] == Rect{54, 21, 50, 20});
  CHECK(after->bounds().y == 41);
}

// Where the only row of a table with a cell for each of `columns` has them, in a width of 200.
// Each cell needs 20 and wants 50.
std::vector<Rect> Place(std::vector<TableColumn> columns, float gap = 0) {
  Cells cells;
  std::vector<TableRow> rows(1);
  for (std::size_t i = 0; i < columns.size(); ++i) {
    rows[0].cells.emplace_back(cells.Make(20, 50));
  }
  const std::size_t count = columns.size();
  TestWindow window(
    Column({}, Table({.columns = std::move(columns), .column_gap = gap}, std::move(rows))));
  window.Paint();
  std::vector<Rect> places;
  places.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    places.push_back(cells[i]);
  }
  return places;
}

std::vector<float> WidthsOf(const std::vector<Rect>& places) {
  std::vector<float> widths;
  widths.reserve(places.size());
  for (const Rect& place : places) {
    widths.push_back(place.width);
  }
  return widths;
}

TEST_CASE("columns have a width, a percentage, a share of the rest or that of their content") {
  using Widths = std::vector<float>;
  CHECK(WidthsOf(Place({{.width = 30}, {}, {.grow = 1}})) == Widths{30, 50, 120});
  CHECK(WidthsOf(Place({{.percent = 25}, {}})) == Widths{50, 50});
  CHECK(WidthsOf(Place({{.percent = 50}, {.percent = 50}}, 20)) == Widths{90, 90});
  CHECK(WidthsOf(Place({{.grow = 1}, {.grow = 3}})) == Widths{50, 150});
  // No narrower than the content can be.
  CHECK(WidthsOf(Place({{.width = 5}, {.percent = 1}, {.grow = 1}})) == Widths{20, 20, 160});
  CHECK(WidthsOf(Place({{.grow = 1}, {.grow = 99}})) == Widths{20, 180});
}

// As Place, but each cell wants the width given for it, and needs 20 or that if it is less.
std::vector<float> WidthsFor(std::vector<TableColumn> columns, const std::vector<float>& wanted) {
  Cells cells;
  std::vector<TableRow> rows(1);
  for (const float width : wanted) {
    rows[0].cells.emplace_back(cells.Make(std::min(width, 20.0F), width));
  }
  TestWindow window(Column({}, Table({.columns = std::move(columns)}, std::move(rows))));
  window.Paint();
  std::vector<float> widths;
  widths.reserve(wanted.size());
  for (std::size_t i = 0; i < wanted.size(); ++i) {
    widths.push_back(cells[i].width);
  }
  return widths;
}

TEST_CASE("columns that expand share what is left by what they hold") {
  using Widths = std::vector<float>;
  CHECK(WidthsFor({{.expand = true}, {.expand = true}}, {75, 25}) == Widths{150, 50});
  CHECK(WidthsFor({{.expand = true}, {}, {.expand = true}}, {30, 40, 10}) == Widths{120, 40, 40});
  CHECK(WidthsFor({{.width = 40}, {.percent = 20}, {.expand = true}}, {10, 10, 30}) ==
        Widths{40, 40, 120});
  CHECK(WidthsFor({{.expand = true}, {.expand = true}}, {0, 50}) == Widths{0, 200});
  CHECK(WidthsFor({{.expand = true}, {.expand = true}}, {0, 0}) == Widths{100, 100});
  // Short of room, they shrink as the columns of their content do.
  CHECK(WidthsFor({{.expand = true}, {}}, {120, 120}) == Widths{100, 100});
  // One that grows takes all that is left.
  CHECK(WidthsFor({{.expand = true}, {.grow = 1}}, {50, 50}) == Widths{50, 150});
}

// As WidthsFor, for two columns that hold 45 and 5, with a heading over both.
std::vector<float> WidthsBelow(std::vector<TableColumn> columns, float smallest, float wanted) {
  Cells cells;
  std::vector<TableRow> rows(2);
  rows[0].cells.emplace_back(cells.Make(45, 45));
  rows[0].cells.emplace_back(cells.Make(5, 5));
  rows[1].cells.emplace_back(cells.Make(smallest, wanted), 2);
  TestWindow window(Column({}, Table({.columns = std::move(columns)}, std::move(rows))));
  window.Paint();
  return {cells[0].width, cells[1].width};
}

TEST_CASE("a cell over columns that expand leaves them their proportions") {
  const std::vector<TableColumn> both{{.expand = true}, {.expand = true}};
  for (const float smallest : {5.0F, 150.0F}) {
    const std::vector<float> widths = WidthsBelow(both, smallest, 150);
    CHECK(widths[0] == doctest::Approx(180));
    CHECK(widths[1] == doctest::Approx(20));
  }
  // It does not widen a column of the content beside one that expands.
  CHECK(WidthsBelow({{}, {.expand = true}}, 5, 150) == std::vector<float>{45, 155});
}

TEST_CASE("what a cell over columns that expand holds counts beside another column") {
  // The first two columns hold nothing of their own, or little.
  for (const float own : {0.0F, 5.0F}) {
    Cells cells;
    std::vector<TableRow> rows(2);
    rows[0].cells.emplace_back(cells.Make(0, 90), 2);
    rows[0].cells.emplace_back(cells.Make(0, 10));
    rows[1].cells.emplace_back(cells.Make(0, own));
    rows[1].cells.emplace_back(cells.Make(0, own));
    TestWindow window(Column(
      {},
      Table({.columns = {{.expand = true}, {.expand = true}, {.expand = true}}}, std::move(rows))));
    window.Paint();
    CHECK(cells[0].width == doctest::Approx(180));
    CHECK(cells[1].width == doctest::Approx(20));
    CHECK(cells[2].width == doctest::Approx(90));
  }
}

TEST_CASE("columns that expand are in proportion though one of them cannot be narrower") {
  // A text beside a picture, below a banner.
  Cells cells;
  std::vector<TableRow> rows(2);
  rows[0].cells.emplace_back(cells.Make(600, 600), 2);
  rows[1].cells.emplace_back(cells.Make(20, 250));
  rows[1].cells.emplace_back(cells.Make(250, 250));
  TestWindow window(
    Column({}, Table({.columns = {{.expand = true}, {.expand = true}}}, std::move(rows))));
  window.Paint(700);
  CHECK(cells[1].width == doctest::Approx(350));
  CHECK(cells[2].width == doctest::Approx(350));
}

TEST_CASE("columns that expand leave the gaps, and shrink before those with a width") {
  using Widths = std::vector<float>;
  CHECK(WidthsOf(Place({{.expand = true}, {.expand = true}}, 20)) == Widths{90, 90});
  CHECK(WidthsOf(Place({{.width = 80}, {.percent = 45}, {.expand = true}})) == Widths{80, 90, 30});
}

TEST_CASE("a table that expands fills a column that expands") {
  Cells cells;
  std::vector<TableRow> inner(1);
  inner[0].cells.emplace_back(cells.Make(5, 30));
  inner[0].cells.emplace_back(cells.Make(5, 10));
  std::vector<TableRow> outer(1);
  outer[0].cells.emplace_back(
    Table({.columns = {{.expand = true}, {.expand = true}}}, std::move(inner)));
  outer[0].cells.emplace_back(cells.Make(5, 40));
  TestWindow window(
    Column({}, Table({.columns = {{.expand = true}, {.expand = true}}}, std::move(outer))));
  window.Paint();
  CHECK(cells[0].width == 75);
  CHECK(cells[1].width == 25);
  CHECK(cells[2].width == 100);
}

TEST_CASE("a table that expands is as wide as its content where there is no limit") {
  Cells cells;
  Element first = cells.Make(100, 200);
  Element second = cells.Make(100, 300);
  TestWindow window(Scroll(Table({.columns = {{.expand = true}, {.expand = true}}},
                                 TableRow(std::move(first), std::move(second))),
                           {.horizontal = true}));
  window.Paint();
  CHECK(cells[0].width == 200);
  CHECK(cells[1].width == 300);
}

TEST_CASE("a table that is short of room shrinks the columns of their content first") {
  using Widths = std::vector<float>;
  // 30 is missing, and the last two can give 30 each.
  CHECK(WidthsOf(Place({{.width = 130}, {}, {}})) == Widths{130, 35, 35});
  // 160 is missing: 30 from the last one, and the rest from the others by what they can give.
  const Widths widths = WidthsOf(Place({{.width = 210}, {.percent = 50}, {}}));
  CHECK(widths[0] == doctest::Approx(210 - (130 * 190.0F / 270)));
  CHECK(widths[1] == doctest::Approx(100 - (130 * 80.0F / 270)));
  CHECK(widths[2] == 20);
  // One that grows has its smallest width.
  CHECK(WidthsOf(Place({{.width = 180}, {}, {.grow = 1}})) == Widths{160, 20, 20});
}

TEST_CASE("a table reaches past its place where its content cannot be narrower") {
  Cells cells;
  TestWindow window(Column({}, Table({}, TableRow(cells.Make(150, 150), cells.Make(150, 180)))));
  window.Paint();
  CHECK(cells[0].width + cells[1].width == 300);
}

TEST_CASE("a cell may cover several columns, with the gaps between them") {
  SUBCASE("which have room for it") {
    Cells cells;
    std::vector<TableRow> rows;
    TableRow first;
    for (int i = 0; i < 3; ++i) {
      first.cells.emplace_back(cells.Make(10, 40));
    }
    rows.push_back(std::move(first));
    TableRow second;
    second.cells.emplace_back(cells.Make(10, 30), 2);
    second.cells.emplace_back(cells.Make(10, 10));
    rows.push_back(std::move(second));
    TestWindow window(Column({}, Table({.column_gap = 5}, std::move(rows))));
    window.Paint();
    CHECK(cells[3] == Rect{0, 10, 85, 10});
    CHECK(cells[4] == Rect{90, 10, 40, 10});
  }
  // Returns the widths of two columns whose cells want 30, below a cell over both that wants 100.
  const auto widths = [](std::vector<TableColumn> columns) {
    Cells cells;
    std::vector<TableRow> rows(2);
    rows[0].cells.emplace_back(cells.Make(80, 100), 2);
    rows[1].cells.emplace_back(cells.Make(10, 30));
    rows[1].cells.emplace_back(cells.Make(10, 30));
    TestWindow window(Column({}, Table({.columns = std::move(columns)}, std::move(rows))));
    window.Paint();
    return std::vector<float>{cells[1].width, cells[2].width};
  };
  CHECK(widths({}) == std::vector<float>{50, 50});
  CHECK(widths({{.width = 30}, {}}) == std::vector<float>{30, 70});
  // The percentage is of the window, so all that is missing goes to the other one.
  const std::vector<float> beside_percent = widths({{.percent = 5}, {}});
  CHECK(beside_percent[0] + beside_percent[1] == doctest::Approx(100));
  CHECK(widths({{}, {.grow = 1}}) == std::vector<float>{30, 170});
  // Two fixed ones only give it what it cannot do without.
  CHECK(widths({{.width = 30}, {.width = 30}}) == std::vector<float>{40, 40});
}

TEST_CASE("a cell that cannot shrink leaves a percentage as it is") {
  // Returns the widths of a column with a percentage and one of the content, below a cell over
  // both.
  const auto widths = [](float percent, float banner, float table, bool bounded = true) {
    Cells cells;
    std::vector<TableRow> rows(2);
    rows[0].cells.emplace_back(cells.Make(banner, banner), 2);
    rows[1].cells.emplace_back(cells.Make(10, 10));
    rows[1].cells.emplace_back(cells.Make(10, 50));
    Element made = Table({.columns = {{.percent = percent}, {}}}, std::move(rows));
    TestWindow window(
      Column({}, bounded ? std::move(made) : Scroll(std::move(made), {.horizontal = true})));
    window.Paint(table, 100);
    return std::vector<float>{cells[1].width, cells[2].width};
  };
  CHECK(widths(30, 600, 600) == std::vector<float>{180, 420});
  CHECK(widths(50, 200, 200) == std::vector<float>{100, 100});
  CHECK(widths(60, 300, 600) == std::vector<float>{360, 50});
  const std::vector<float> scrolled = widths(50, 200, 100, false);
  CHECK(scrolled[0] + scrolled[1] == 200);
}

TEST_CASE("a table with percentages fits into the narrowest width that it asks for") {
  Cells cells;
  std::vector<TableRow> rows(2);
  rows[0].cells.emplace_back(cells.Make(180, 180), 3);
  rows[1].cells.emplace_back(cells.Make(130, 130), 2);
  rows[1].cells.emplace_back(cells.Make(0, 0));
  Probed next(40, 10);
  TestWindow window(Row({},
                        Table({.columns = {{.percent = 20}, {}, {.percent = 60}}}, std::move(rows)),
                        std::move(next.element)));
  window.Paint(230, 100);
  CHECK(cells[0].width <= next.probe->bounds().x + 0.01F);
  CHECK(cells[1].width >= 129.99F);
}

TEST_CASE("a cell over percentages does not count as room for one that shares a column with it") {
  Cells cells;
  std::vector<TableRow> rows(2);
  rows[0].cells.emplace_back(cells.Make(10, 300), 2);
  rows[1].cells.emplace_back(cells.Make(10, 10));
  rows[1].cells.emplace_back(cells.Make(10, 230), 2);
  TestWindow window(
    Column({}, Table({.columns = {{.percent = 10}, {.percent = 10}, {}}}, std::move(rows))));
  window.Paint(800, 100);
  CHECK(cells[2].width == doctest::Approx(230));
}

TEST_CASE("rows of a table may have fewer or more cells than there are columns") {
  Cells cells;
  std::vector<TableRow> rows(3);
  rows[0].cells.emplace_back(cells.Make(10, 20));
  rows[2].cells.emplace_back(cells.Make(10, 20));
  rows[2].cells.emplace_back(cells.Make(10, 30));
  TestWindow window(Column({}, Table({.columns = {{.width = 40}}, .row_gap = 2}, std::move(rows))));
  window.Paint();
  CHECK(cells[0] == Rect{0, 0, 40, 10});
  CHECK(cells[1] == Rect{0, 14, 40, 10});
  CHECK(cells[2] == Rect{40, 14, 30, 10});
}

TEST_CASE("all of a table can be seen in a scroll to the side") {
  const std::string words = "one two three four five six seven eight nine ten eleven twelve";
  const auto height = [&words](std::vector<TableColumn> columns, float width = 200) {
    Probed below(5, 5);
    const Probe* after = below.probe;
    TestWindow window(
      Column({},
             Scroll(Table({.columns = std::move(columns)}, TableRow(Text(words), Text("x"))),
                    {.horizontal = true}),
             std::move(below.element)));
    window.Paint(width, 400);
    return after->bounds().y;
  };
  // Columns that grow have room for their content, and a text wraps in a part of the width.
  CHECK(height({{.grow = 1}, {.grow = 1}}) == LineHeight());
  CHECK(height({{.percent = 30}, {}}) > 2 * LineHeight());
  CHECK(height({{.percent = 30}, {}}, 1000) == TextSize(words, 300).height);
}

TEST_CASE("an empty table takes nothing") {
  Probed below(5, 5);
  const Probe* after = below.probe;
  TestWindow window(Column({}, Table({.column_gap = 5, .row_gap = 5}), std::move(below.element)));
  window.Paint();
  CHECK(after->bounds().y == 0);
}

TEST_CASE("a box as a cell fills it, and places what is in it") {
  Probed low(20, 10);
  const Probe* probe = low.probe;
  TestWindow window(Column(
    {}, Table({.columns = {{.width = 50}}},
              TableRow(Box({.fill = kRed, .vertical = Align::kCenter}, std::move(low.element)),
                       Probed(20, 40).element))));
  const Frame frame = window.Paint();
  CHECK(probe->bounds() == Rect{0, 15, 50, 10});
  CHECK(Filled(frame, kRed) == std::vector<Rect>{{0, 0, 50, 40}});
}

TEST_CASE("the text of a cell wraps in its column, and a new text lays the table out again") {
  const Signal<std::string> text{"one two three four five six seven"};
  Probed below(5, 5);
  const Probe* after = below.probe;
  TestWindow window(
    Column({}, Table({.columns = {{.width = 80}, {.grow = 1}}}, TableRow(Text(text), Text("a"))),
           std::move(below.element)));
  window.Paint();
  CHECK(after->bounds().y == TextSize(text.get(), 80).height);
  text.set("one");
  window.Paint();
  CHECK(after->bounds().y == LineHeight());
}

TEST_CASE("a table in a row shrinks to what its content needs") {
  Cells cells;
  Element first = cells.Make(15, 60);
  Element second = cells.Make(15, 60);
  Probed rest(150, 10);
  const Probe* after = rest.probe;
  TestWindow window(Row({},
                        Table({.column_gap = 10}, TableRow(std::move(first), std::move(second))),
                        std::move(rest.element)));
  window.Paint();
  CHECK(after->bounds().x == 50);
  CHECK(cells[1] == Rect{30, 0, 20, 10});
}

TEST_CASE("tables in each other are not measured more often the deeper they are") {
  const auto measures = [](int depth) {
    auto widget = std::make_unique<Stretchy>(20, 400, 10);
    const Stretchy* inner = widget.get();
    Element element(std::move(widget));
    for (int i = 0; i < depth; ++i) {
      element = Table({.columns = {{.percent = 90}, {.width = 5}}},
                      TableRow(Box({.padding = Insets::All(1)}, std::move(element)), Text("a")));
    }
    TestWindow window(Column({}, std::move(element)));
    window.Paint(800);
    return inner->measures;
  };
  CHECK(measures(12) <= measures(2) + 10);
}

}  // namespace
}  // namespace mimikit
