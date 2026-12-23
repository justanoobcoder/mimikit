// Box, and the Separator that divides what is in one.

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/follow.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

class BoxWidget : public Widget {
 public:
  BoxWidget(BoxOptions options, Element child)
      : Widget(Role::kGroup),
        radius_(options.radius),
        corners_(options.corners),
        border_width_(options.border_width),
        fill_across_(options.fill_direction == GradientDirection::kRight),
        padding_(options.padding),
        width_(options.width),
        height_(options.height) {
    Append(std::move(child).Take());
    FollowColor(fill_effect_, std::move(options.fill), fill_);
    FollowColor(border_effect_, std::move(options.border), border_);
    if (fill_) {
      FollowColor(fill_end_effect_, std::move(options.fill_end), fill_end_);
    }
  }

  void Paint(Painter& painter) override {
    if (fill_ || border_) {
      const Theme& theme = painter.theme();
      RoundedRect rect{.rect = Area(), .radius = radius_, .corners = corners_};
      if (fill_) {
        rect.fill = Resolve(theme, *fill_);
      }
      if (fill_end_) {
        rect.fill_end = Resolve(theme, *fill_end_);
        rect.fill_across = fill_across_;
      }
      if (border_) {
        rect.border_width = border_width_;
        rect.border_color = Resolve(theme, *border_);
      }
      painter.DrawRect(rect);
    }
    Widget::Paint(painter);
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    const float across = padding_.left + padding_.right;
    const float along = padding_.top + padding_.bottom;
    const Size max{.width = std::min(width_.value_or(kUnbounded), constraints.max.width),
                   .height = std::min(height_.value_or(kUnbounded), constraints.max.height)};
    const Size child =
      children()[0]->Measure({.max = {.width = std::max(max.width - across, 0.0F),
                                      .height = std::max(max.height - along, 0.0F)}},
                             context);
    return {.width = width_.value_or(child.width + across),
            .height = height_.value_or(child.height + along)};
  }

  float OnMinWidth(LayoutContext& context) override {
    return width_ ? *width_ : children()[0]->MinWidth(context) + padding_.left + padding_.right;
  }

  void OnArrange(LayoutContext& context) override {
    const Rect area = Area();
    children()[0]->Arrange({.x = area.x + padding_.left,
                            .y = area.y + padding_.top,
                            .width = std::max(area.width - padding_.left - padding_.right, 0.0F),
                            .height = std::max(area.height - padding_.top - padding_.bottom, 0.0F)},
                           context);
  }

 private:
  void FollowColor(std::optional<Effect>& effect, std::optional<Prop<ThemedColor>> color,
                   std::optional<ThemedColor>& shown) {
    if (color) {
      Follow(effect, *std::move(color), [this, &shown](ThemedColor value) {
        if (value != shown) {
          shown = value;
          RequestPaint();
        }
      });
    }
  }

  // The part of bounds() that the box takes: a fixed side is not stretched.
  Rect Area() const {
    return {.x = bounds().x,
            .y = bounds().y,
            .width = std::min(width_.value_or(kUnbounded), bounds().width),
            .height = std::min(height_.value_or(kUnbounded), bounds().height)};
  }

  const float radius_;
  const std::optional<Corners> corners_;
  const float border_width_;
  const bool fill_across_;
  const Insets padding_;
  const std::optional<float> width_;
  const std::optional<float> height_;
  std::optional<ThemedColor> fill_;
  std::optional<ThemedColor> border_;
  std::optional<ThemedColor> fill_end_;
  // Last, so that they stop before what they write to is destroyed.
  std::optional<Effect> fill_effect_;
  std::optional<Effect> border_effect_;
  std::optional<Effect> fill_end_effect_;
};

class SeparatorWidget : public Widget {
 public:
  // `axis` is the one the line runs along.
  explicit SeparatorWidget(Axis axis) : Widget(Role::kSeparator), axis_(axis) {}

  void Paint(Painter& painter) override {
    const Point start{.x = bounds().x, .y = bounds().y};
    if (axis_ == Axis::kHorizontal) {
      painter.DrawSeparator(start, bounds().width, painter.theme().border);
    } else {
      painter.DrawVerticalSeparator(start, bounds().height, painter.theme().border);
    }
  }

 protected:
  // Without a length of its own, so that it does not widen the Column or heighten the Row it is in.
  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& /*context*/) override {
    return axis_ == Axis::kHorizontal ? Size{.height = style::kSeparatorWidth}
                                      : Size{.width = style::kSeparatorWidth};
  }

 private:
  const Axis axis_;
};

}  // namespace

Element Box(BoxOptions options, Element child) {
  return Element(std::make_unique<BoxWidget>(std::move(options), std::move(child)));
}

Element Separator() { return Element(std::make_unique<SeparatorWidget>(Axis::kHorizontal)); }

Element VerticalSeparator() { return Element(std::make_unique<SeparatorWidget>(Axis::kVertical)); }

}  // namespace mimikit
