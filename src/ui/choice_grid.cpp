// ChoiceGrid: contents in rows, of which one is chosen.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/choices.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// How much wider than the room a row may be before its last item goes to the next one, so that
// rounding moves nothing that fits.
constexpr float kTolerance = 1.0F / 64;

// A content with the room for the line around it, and its name below. To assistive technology it
// is a text, the name, which hides what is in it.
class ChoiceCell final : public Widget {
 public:
  ChoiceCell(ChoiceItem item, bool show_name) : Widget(Role::kText), name_(std::move(item.name)) {
    Append((item.content ? Untracked(item.content) : Column({})).Take());
    if (show_name) {
      // The weight of a Text is fixed, so there is one for each.
      for (const int weight : {400, 600}) {
        Append(Text(name_, {.weight = weight, .max_lines = 1}).Take());
      }
    }
  }

  // Where the line around the content goes.
  Rect Outline() const {
    Rect outline = bounds();
    outline.height -= name_height_;
    return outline;
  }

  void PaintAs(Painter& painter, bool chosen) {
    PaintChild(painter, *children()[0]);
    if (children().size() > 1) {
      PaintChild(painter, *children()[chosen ? 2 : 1]);
    }
  }

  void Describe(AccessibleNode& node) const override { node.name = name_; }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    constexpr float kInsets = 2 * style::kChoiceInset;
    const Constraints inner{
      .max = {.width = std::max(constraints.max.width - kInsets, 0.0F), .height = kUnbounded}};
    Size size = children()[0]->Measure(inner, context);
    size.height += MeasureName(inner, context);
    for (std::size_t i = 1; i < children().size(); ++i) {
      size.width = std::max(size.width, children()[i]->Measure(inner, context).width);
    }
    return {.width = size.width + kInsets, .height = size.height + kInsets};
  }

  float OnMinWidth(LayoutContext& context) override {
    float width = 0;
    for (const std::unique_ptr<Widget>& child : children()) {
      width = std::max(width, child->MinWidth(context));
    }
    return width + (2 * style::kChoiceInset);
  }

  void OnArrange(LayoutContext& context) override {
    const float width = std::max(bounds().width - (2 * style::kChoiceInset), 0.0F);
    const Constraints inner{.max = {.width = width, .height = kUnbounded}};
    name_height_ = MeasureName(inner, context);
    const Rect outline = Outline();
    children()[0]->Arrange({.x = outline.x + style::kChoiceInset,
                            .y = outline.y + style::kChoiceInset,
                            .width = width,
                            .height = std::max(outline.height - (2 * style::kChoiceInset), 0.0F)},
                           context);
    for (std::size_t i = 1; i < children().size(); ++i) {
      const Size name = children()[i]->Measure(inner, context);
      children()[i]->Arrange({.x = bounds().x + ((bounds().width - name.width) / 2),
                              .y = outline.y + outline.height + style::kChoiceNameGap,
                              .width = name.width,
                              .height = name.height},
                             context);
    }
  }

 private:
  // Returns what the name takes below the outline, 0 without one.
  float MeasureName(const Constraints& inner, LayoutContext& context) const {
    float height = 0;
    for (std::size_t i = 1; i < children().size(); ++i) {
      height =
        std::max(height, children()[i]->Measure(inner, context).height + style::kChoiceNameGap);
    }
    return height;
  }

  const std::string name_;
  float name_height_ = 0;  // Of the last layout.
};

class ChoiceGridWidget final : public Choices {
 public:
  explicit ChoiceGridWidget(ChoiceGridOptions options)
      : Choices(options.selected, std::move(options.disabled), std::move(options.accessible_name)),
        columns_(options.columns),
        gap_(options.gap),
        radius_(options.radius) {
    for (ChoiceItem& item : options.items) {
      auto cell = std::make_unique<ChoiceCell>(std::move(item), options.show_names);
      cells_.push_back(cell.get());
      Append(std::move(cell));
    }
  }

  // The chosen item, as the keys may move it out of view.
  Rect FocusArea() const override {
    const int place = chosen();
    return place >= 0 && std::cmp_less(place, areas().size())
             ? areas()[static_cast<std::size_t>(place)]
             : bounds();
  }

  bool OnKey(const KeyEvent& event) override {
    const bool down = event.key == Key::kDown;
    if (event.pressed && !HasCommandModifier(event.modifiers) && !disabled() && !cells_.empty() &&
        (down || event.key == Key::kUp)) {
      Choose(Beside(down));
    } else if (!Choices::OnKey(event)) {
      return false;
    }
    RevealFocus();
    return true;
  }

  void Paint(Painter& painter) override {
    const Theme& theme = painter.theme();
    if (look().ring) {
      painter.DrawRect({.rect = bounds(),
                        .radius = radius_ + style::kChoiceInset + style::kToggleRingSpace,
                        .border_width = style::kRingWidth,
                        .border_color = theme.ring});
    }
    const Color outer = painter.text_color();
    for (std::size_t i = 0; i < cells_.size(); ++i) {
      if (!painter.Visible(areas()[i])) {
        continue;
      }
      const ItemState state = StateOf(i);
      if (state != ItemState::kNormal) {
        painter.DrawRect({.rect = cells_[i]->Outline(),
                          .radius = radius_ + style::kChoiceInset,
                          .border_width = style::kChoiceLineWidth,
                          .border_color = LineColor(theme, state)});
      }
      const bool chosen = state == ItemState::kChosen;
      if (disabled()) {
        painter.set_text_color(theme.disabled_text);
      } else {
        painter.set_text_color(chosen ? outer : theme.secondary_text);
      }
      cells_[i]->PaintAs(painter, chosen);
    }
    painter.set_text_color(outer);
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    return Place(constraints.max.width, context).size;
  }

  float OnMinWidth(LayoutContext& context) override {
    float widest = 0;
    for (ChoiceCell* cell : cells_) {
      widest = std::max(widest, cell->MinWidth(context));
    }
    return RowWidth(widest) + kEdges;
  }

  void OnArrange(LayoutContext& context) override {
    std::vector<Rect> areas = Place(bounds().width, context).areas;
    for (std::size_t i = 0; i < areas.size(); ++i) {
      areas[i].x += bounds().x;
      areas[i].y += bounds().y;
      cells_[i]->Arrange(areas[i], context);
    }
    set_areas(std::move(areas));
  }

 private:
  // The room for the focus ring, on both sides.
  static constexpr float kEdges = 2 * style::kToggleRingSpace;

  struct Placed {
    std::vector<Rect> areas{};  // Relative to the top left corner of the grid.
    Size size{};
  };

  static Color LineColor(const Theme& theme, ItemState state) {
    if (state == ItemState::kChosen) {
      return theme.ring;
    }
    return state == ItemState::kPressed ? theme.secondary_text : theme.field_border;
  }

  // Returns the width of a full row of items that are `width` wide, or without columns of one.
  float RowWidth(float width) const {
    const auto count = static_cast<float>(ColumnCount().value_or(1));
    return (count * width) + ((count - 1) * gap_);
  }

  std::optional<int> ColumnCount() const {
    return columns_ ? std::optional(std::max(*columns_, 1)) : std::nullopt;
  }

  // Returns how wide each item is in `room`, or without columns may be at most.
  float ItemWidth(float room, LayoutContext& context) const {
    if (!columns_) {
      return room;
    }
    if (std::isfinite(room)) {
      return std::max((room - RowWidth(0)) / static_cast<float>(*ColumnCount()), 0.0F);
    }
    float widest = 0;
    for (ChoiceCell* cell : cells_) {
      widest = std::max(widest, cell->Measure({}, context).width);
    }
    return widest;
  }

  // Places the items for a grid of at most `width`.
  Placed Place(float width, LayoutContext& context) const {
    const float room = std::max(width - kEdges, 0.0F);
    const float item_width = ItemWidth(room, context);
    const auto columns = static_cast<std::size_t>(ColumnCount().value_or(0));
    Placed placed;
    placed.areas.reserve(cells_.size());
    float x = 0;
    float y = 0;
    float height = 0;  // Of the row.
    float widest = 0;
    std::size_t row = 0;  // Its first item.
    // Makes the items of the row as high as the highest.
    const auto end_row = [&placed, &row, &height] {
      for (; row < placed.areas.size(); ++row) {
        placed.areas[row].height = height;
      }
    };
    for (std::size_t i = 0; i < cells_.size(); ++i) {
      Size size = cells_[i]->Measure({.max = {.width = item_width, .height = kUnbounded}}, context);
      if (columns > 0) {
        size.width = item_width;
      }
      const bool full = columns > 0 ? i % columns == 0 : x + size.width > room + kTolerance;
      if (full && i > row) {
        end_row();
        x = 0;
        y += height + gap_;
        height = 0;
      }
      placed.areas.push_back({.x = style::kToggleRingSpace + x,
                              .y = style::kToggleRingSpace + y,
                              .width = size.width,
                              .height = size.height});
      height = std::max(height, size.height);
      widest = std::max(widest, x + size.width);
      x += size.width + gap_;
    }
    end_row();
    placed.size = {.width = (columns > 0 ? RowWidth(item_width) : widest) + kEdges,
                   .height = y + height + kEdges};
    return placed;
  }

  // Returns the item in the row below or above that is the nearest to the chosen one, which is
  // that one itself if there is no such row.
  int Beside(bool down) const {
    const int from = chosen();
    if (from < 0 || std::cmp_greater_equal(from, areas().size())) {
      return from;
    }
    const auto middle = [](const Rect& area) { return area.x + (area.width / 2); };
    const Rect& start = areas()[static_cast<std::size_t>(from)];
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < areas().size(); ++i) {
      const Rect& area = areas()[i];
      if (down ? area.y <= start.y : area.y >= start.y) {
        continue;
      }
      const float rows =
        best ? std::abs(area.y - start.y) - std::abs(areas()[*best].y - start.y) : -1;
      if (rows < 0 || (rows == 0 && std::abs(middle(area) - middle(start)) <
                                      std::abs(middle(areas()[*best]) - middle(start)))) {
        best = i;
      }
    }
    return best ? static_cast<int>(*best) : from;
  }

  const std::optional<int> columns_;
  const float gap_;
  const float radius_;
  std::vector<ChoiceCell*> cells_;  // The children.
};

}  // namespace

Element ChoiceGrid(ChoiceGridOptions options) {
  return Element(std::make_unique<ChoiceGridWidget>(std::move(options)));
}

}  // namespace mimikit
