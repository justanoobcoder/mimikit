// Table, whose cells share the widths of their columns.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <numeric>
#include <utility>
#include <vector>

#include "mimikit/widgets.hpp"
#include "ui/share.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

class TableWidget final : public Widget {
 public:
  TableWidget(TableOptions options, std::vector<TableRow> rows)
      : Widget(Role::kGroup), options_(std::move(options)) {
    std::size_t columns = options_.columns.size();
    for (TableRow& row : rows) {
      std::size_t column = 0;
      for (TableCell& cell : row.cells) {
        const auto covered = static_cast<std::size_t>(std::max(cell.columns, 1));
        cells_.push_back({.column = column, .columns = covered});
        column += covered;
        Append(std::move(cell.content).Take());
      }
      columns = std::max(columns, column);
      row_ends_.push_back(cells_.size());
    }
    options_.columns.resize(columns);
  }

  bool only_places() const override { return true; }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    const std::vector<float> widths = Widths(constraints.max.width, context);
    const std::vector<float> heights = Heights(widths, context);
    Size size{.width = Sum(widths) + Gaps(widths.size(), options_.column_gap),
              .height = Sum(heights) + Gaps(heights.size(), options_.row_gap)};
    // Else the columns that depend on the width would get less once the table is arranged.
    if (std::isfinite(constraints.max.width) &&
        std::ranges::any_of(options_.columns, [](const TableColumn& column) {
          const Kind kind = KindOf(column);
          return kind == Kind::kPercent || kind == Kind::kGrow || kind == Kind::kExpand;
        })) {
      size.width = std::max(size.width, constraints.max.width);
    }
    return size;
  }

  float OnMinWidth(LayoutContext& context) override {
    const std::vector<float> smallest = Smallest(Contents(context), kUnbounded, context);
    return Sum(smallest) + Gaps(smallest.size(), options_.column_gap);
  }

  void OnArrange(LayoutContext& context) override {
    const std::vector<float> widths = Widths(bounds().width, context);
    const std::vector<float> heights = Heights(widths, context);
    std::vector<float> lefts;
    float x = bounds().x;
    for (const float width : widths) {
      lefts.push_back(x);
      x += width + options_.column_gap;
    }
    float y = bounds().y;
    std::size_t cell = 0;
    for (std::size_t row = 0; row < heights.size(); ++row) {
      for (; cell < row_ends_[row]; ++cell) {
        children()[cell]->Arrange({.x = lefts[cells_[cell].column],
                                   .y = y,
                                   .width = WidthOf(cells_[cell], widths),
                                   .height = heights[row]},
                                  context);
      }
      y += heights[row] + options_.row_gap;
    }
  }

 private:
  enum class Kind { kContent, kExpand, kFixed, kPercent, kGrow };

  // The place of a child.
  struct Cell {
    std::size_t column = 0;
    std::size_t columns = 1;
  };

  static Kind KindOf(const TableColumn& column) {
    if (column.width) {
      return Kind::kFixed;
    }
    if (column.percent) {
      return Kind::kPercent;
    }
    if (column.grow > 0) {
      return Kind::kGrow;
    }
    return column.expand ? Kind::kExpand : Kind::kContent;
  }

  static float Sum(const std::vector<float>& lengths) {
    return std::accumulate(lengths.begin(), lengths.end(), 0.0F);
  }

  static float Gaps(std::size_t count, float gap) {
    return count > 1 ? gap * static_cast<float>(count - 1) : 0;
  }

  // Returns the width of a cell with the gaps that it covers.
  float WidthOf(const Cell& cell, const std::vector<float>& widths) const {
    const auto first = widths.begin() + static_cast<std::ptrdiff_t>(cell.column);
    return std::accumulate(first, first + static_cast<std::ptrdiff_t>(cell.columns), 0.0F) +
           Gaps(cell.columns, options_.column_gap);
  }

  // Returns those of the columns of `cell` whose kind `takes` accepts.
  template <typename Takes>
  std::vector<std::size_t> ColumnsOf(const Cell& cell, Takes takes) const {
    std::vector<std::size_t> columns;
    for (std::size_t column = cell.column; column < cell.column + cell.columns; ++column) {
      if (takes(KindOf(options_.columns[column]))) {
        columns.push_back(column);
      }
    }
    return columns;
  }

  // Shares `free` among `takers`, columns that expand, so that their widths get as close to the
  // proportions of their `contents` as they can, or to equal ones if they have none. No column gets
  // narrower.
  static void Expand(std::vector<float>& widths, const std::vector<float>& contents,
                     const std::vector<std::size_t>& takers, float free) {
    float sum = 0;
    for (const std::size_t column : takers) {
      sum += contents[column];
    }
    std::vector<Growing> growing(widths.size());
    for (const std::size_t column : takers) {
      if (sum <= 0 || contents[column] > 0) {
        growing[column] = {.factor = sum > 0 ? contents[column] : 1, .min = widths[column]};
        free += widths[column];
      }
    }
    const std::vector<float> shares = Share(growing, free);
    for (const std::size_t column : takers) {
      // A column without content has no share, and stays as it is.
      widths[column] = std::max(widths[column], shares[column]);
    }
  }

  // Widens the columns of `cell` that have a percentage up to that of `room`, by `missing` at most.
  // Returns what is still missing.
  float FillPercentages(const Cell& cell, float room, float missing,
                        std::vector<float>& widths) const {
    for (const std::size_t column :
         ColumnsOf(cell, [](Kind kind) { return kind == Kind::kPercent; })) {
      const float share = room * *options_.columns[column].percent / 100;
      const float more = std::clamp(share - widths[column], 0.0F, missing);
      widths[column] += more;
      missing -= more;
    }
    return missing;
  }

  // Makes the columns of `widths` at least as wide as `needed` says of each cell. What a cell over
  // several columns needs beyond them goes to those of its columns that grow, or else to those that
  // expand, by their `contents`, or else to those without a width of their own, or else, with
  // `all`, to each of them.
  //
  // In a table with a bound, whose columns have `room`, a percentage is such a width. With `all`,
  // the columns that have one first get up to that.
  template <typename Needed>
  void Widen(std::vector<float>& widths, const std::vector<float>& contents, bool all, float room,
             Needed needed) const {
    const bool bounded = std::isfinite(room);
    for (std::size_t i = 0; i < cells_.size(); ++i) {
      if (cells_[i].columns == 1) {
        float& width = widths[cells_[i].column];
        width = std::max(width, needed(i));
      }
    }
    for (std::size_t i = 0; i < cells_.size(); ++i) {
      const Cell& cell = cells_[i];
      if (cell.columns == 1) {
        continue;
      }
      float missing = needed(i) - WidthOf(cell, widths);
      if (missing <= 0) {
        continue;
      }
      std::vector<std::size_t> takers =
        ColumnsOf(cell, [](Kind kind) { return kind == Kind::kGrow; });
      if (takers.empty()) {
        takers = ColumnsOf(cell, [](Kind kind) { return kind == Kind::kExpand; });
        if (!takers.empty()) {
          Expand(widths, contents, takers, missing);
          continue;
        }
      }
      if (takers.empty()) {
        if (bounded && all) {
          missing = FillPercentages(cell, room, missing, widths);
        }
        takers = ColumnsOf(cell, [bounded](Kind kind) {
          return kind != Kind::kFixed && (!bounded || kind != Kind::kPercent);
        });
      }
      if (takers.empty() && all) {
        takers = ColumnsOf(cell, [](Kind kind) { return kind == Kind::kPercent; });
      }
      if (takers.empty() && all) {
        takers = ColumnsOf(cell, [](Kind /*kind*/) { return true; });
      }
      for (const std::size_t column : takers) {
        widths[column] += missing / static_cast<float>(takers.size());
      }
    }
  }

  // Returns the width that the cells of each column that expands would like, without the cells over
  // several columns, and 0 for the other columns.
  std::vector<float> Contents(LayoutContext& context) const {
    std::vector<float> widths(options_.columns.size());
    for (std::size_t i = 0; i < cells_.size(); ++i) {
      const Cell& cell = cells_[i];
      if (cell.columns == 1 && KindOf(options_.columns[cell.column]) == Kind::kExpand) {
        widths[cell.column] =
          std::max(widths[cell.column], children()[i]->Measure({}, context).width);
      }
    }
    return widths;
  }

  // Returns the narrowest width of each column. `room` is as for Widen.
  std::vector<float> Smallest(const std::vector<float>& contents, float room,
                              LayoutContext& context) const {
    std::vector<float> widths(options_.columns.size());
    Widen(widths, contents, true, room,
          [&](std::size_t i) { return children()[i]->MinWidth(context); });
    return widths;
  }

  // Takes `missing` from the columns that `shrinks` says, each in proportion to how far it is above
  // its smallest width. Returns what is still missing.
  template <typename Shrinks>
  static float Shrink(std::vector<float>& widths, const std::vector<float>& smallest, float missing,
                      Shrinks shrinks) {
    float slack = 0;
    for (std::size_t i = 0; i < widths.size(); ++i) {
      slack += shrinks(i) ? widths[i] - smallest[i] : 0;
    }
    if (missing <= 0 || slack <= 0) {
      return missing;
    }
    const float part = std::min(missing / slack, 1.0F);
    for (std::size_t i = 0; i < widths.size(); ++i) {
      if (shrinks(i)) {
        widths[i] -= (widths[i] - smallest[i]) * part;
      }
    }
    return missing - (slack * part);
  }

  // Returns the width of each column in a table that may be `max` wide.
  std::vector<float> Widths(float max, LayoutContext& context) const {
    const std::vector<TableColumn>& columns = options_.columns;
    const std::vector<float> contents = Contents(context);
    const bool bounded = std::isfinite(max);
    // Without the gaps. Infinite without a bound.
    const float room = std::max(max - Gaps(columns.size(), options_.column_gap), 0.0F);
    std::vector<float> smallest = Smallest(contents, room, context);
    if (Sum(smallest) > room + style::kFitTolerance) {
      // Where cells over several columns overlap, less may do without regard to the percentages,
      // and OnMinWidth has promised that.
      std::vector<float> even = Smallest(contents, kUnbounded, context);
      if (Sum(even) < Sum(smallest)) {
        smallest = std::move(even);
      }
    }

    std::vector<float> widths = smallest;
    for (std::size_t i = 0; i < columns.size(); ++i) {
      if (KindOf(columns[i]) == Kind::kFixed) {
        widths[i] = std::max(widths[i], *columns[i].width);
      } else if (bounded && KindOf(columns[i]) == Kind::kPercent) {
        widths[i] = std::max(widths[i], room * *columns[i].percent / 100);
      }
    }
    // What the content would like. No limit is given, so that this is the same however wide the
    // table is: a table in a table in a table is then not measured anew for each of them.
    Widen(widths, contents, false, room, [&](std::size_t i) {
      const Cell& cell = cells_[i];
      const Kind kind = KindOf(columns[cell.column]);
      // A percentage is of a known width here, as a fixed one is.
      const bool fixed =
        cell.columns == 1 && (kind == Kind::kFixed || (bounded && kind == Kind::kPercent));
      return fixed ? 0 : children()[i]->Measure({}, context).width;
    });
    if (!bounded) {
      // Wide enough that sharing this width gives each growing column at least what it wants.
      float unit = 0;
      for (std::size_t i = 0; i < columns.size(); ++i) {
        if (KindOf(columns[i]) == Kind::kGrow) {
          unit = std::max(unit, widths[i] / columns[i].grow);
        }
      }
      for (std::size_t i = 0; i < columns.size(); ++i) {
        if (KindOf(columns[i]) == Kind::kGrow) {
          widths[i] = unit * columns[i].grow;
        }
      }
      return widths;
    }

    std::vector<Growing> growing(columns.size());
    float held = 0;  // The smallest widths of the columns that grow.
    float used = 0;  // The widths of the others.
    for (std::size_t i = 0; i < columns.size(); ++i) {
      if (KindOf(columns[i]) == Kind::kGrow) {
        growing[i] = {.factor = columns[i].grow, .min = smallest[i]};
        held += smallest[i];
        continue;
      }
      if (KindOf(columns[i]) == Kind::kPercent) {
        widths[i] = std::max(room * *columns[i].percent / 100, smallest[i]);
      }
      used += widths[i];
    }
    float missing = used + held - room;
    if (missing > style::kFitTolerance) {
      missing = Shrink(widths, smallest, missing, [&](std::size_t i) {
        return KindOf(columns[i]) == Kind::kContent || KindOf(columns[i]) == Kind::kExpand;
      });
      Shrink(widths, smallest, missing, [&](std::size_t i) {
        return KindOf(columns[i]) == Kind::kFixed || KindOf(columns[i]) == Kind::kPercent;
      });
    }
    if (missing < 0 &&
        std::ranges::none_of(
          columns, [](const TableColumn& column) { return KindOf(column) == Kind::kGrow; })) {
      const Cell all{.column = 0, .columns = columns.size()};
      // By all that they hold now, so that what a cell over several columns holds counts too.
      Expand(widths, std::vector<float>(widths),
             ColumnsOf(all, [](Kind kind) { return kind == Kind::kExpand; }), -missing);
    }
    const std::vector<float> shares = Share(growing, std::max(room - used, 0.0F));
    for (std::size_t i = 0; i < columns.size(); ++i) {
      if (KindOf(columns[i]) == Kind::kGrow) {
        widths[i] = shares[i];
      }
    }
    return widths;
  }

  // Returns the height of each row.
  std::vector<float> Heights(const std::vector<float>& widths, LayoutContext& context) const {
    std::vector<float> heights;
    std::size_t cell = 0;
    for (const std::size_t end : row_ends_) {
      float height = 0;
      for (; cell < end; ++cell) {
        const float width = WidthOf(cells_[cell], widths);
        const Constraints constraints{.min = {.width = width},
                                      .max = {.width = width, .height = kUnbounded}};
        height = std::max(height, children()[cell]->Measure(constraints, context).height);
      }
      heights.push_back(height);
    }
    return heights;
  }

  TableOptions options_;               // With an entry for each column.
  std::vector<Cell> cells_;            // Of each child, row by row.
  std::vector<std::size_t> row_ends_;  // The place after the last cell of each row.
};

}  // namespace

Element Table(TableOptions options, std::vector<TableRow> rows) {
  return Element(std::make_unique<TableWidget>(std::move(options), std::move(rows)));
}

}  // namespace mimikit
