// Box, and the Separator that divides what is in one.

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/align.hpp"
#include "ui/follow.hpp"
#include "ui/follow_color.hpp"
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
        shadow_(options.shadow),
        fill_across_(options.fill_direction == GradientDirection::kRight),
        clip_(options.clip),
        padding_(options.padding),
        horizontal_(options.horizontal),
        vertical_(options.vertical) {
    Append(std::move(child).Take());
    FollowSides({.width = std::move(options.width),
                 .height = std::move(options.height),
                 .min_width = std::move(options.min_width),
                 .max_width = std::move(options.max_width),
                 .min_height = std::move(options.min_height),
                 .max_height = std::move(options.max_height)});
    FollowColor(*this, fill_effect_, std::move(options.fill), fill_);
    FollowColor(*this, border_effect_, std::move(options.border), border_);
    FollowShown(*this, borders_effect_, std::move(options.borders), borders_);
    if (fill_) {
      FollowColor(*this, fill_end_effect_, std::move(options.fill_end), fill_end_);
    }
  }

  bool only_places() const override { return !fill_; }
  Constraints limits() const override { return limits_; }
  bool clips_children() const override { return clip_; }
  Rect ClipArea() const override { return clip_ ? Area() : bounds(); }

  // Beside a fixed side that was stretched, the box itself is not there.
  Widget* HitTest(Point point) override {
    if (clip_ && !InOutline(point)) {
      return nullptr;
    }
    Widget* hit = Widget::HitTest(point);
    return hit == this && !Contains(Area(), point) ? nullptr : hit;
  }

  void Paint(Painter& painter) override {
    if (fill_ || border_) {
      const Theme& theme = painter.theme();
      if (fill_ && shadow_ > 0) {
        painter.DrawRect({.rect = Area(),
                          .radius = std::max(radius_, shadow_),
                          .fill = theme.shadow,
                          .blur = shadow_});
      }
      RoundedRect rect{.rect = Area(), .radius = radius_, .corners = corners_};
      if (fill_) {
        rect.fill = Resolve(theme, *fill_);
      }
      if (fill_end_) {
        rect.fill_end = Resolve(theme, *fill_end_);
        rect.fill_across = fill_across_;
      }
      if (border_) {
        // The clip is on whole pixels, and must leave neither a gap nor a part of the line.
        rect.border_width = clip_ ? LineWidth(painter) : border_width_;
        rect.border_color = Resolve(theme, *border_);
      }
      painter.DrawRect(rect);
    }
    if (borders_ != Borders()) {
      PaintBorders(painter);
    }
    if (clip_) {
      PushInnerClip(painter);
    }
    {
      const OnFill on_fill(painter, fill_, fill_end_);
      const OnSidebar on_sidebar(painter, fill_);
      Widget::Paint(painter);
    }
    if (clip_) {
      painter.PopClip();
    }
  }

 protected:
  Rect DrawnArea() const override {
    return {.x = bounds().x - shadow_,
            .y = bounds().y - shadow_,
            .width = bounds().width + (2 * shadow_),
            .height = bounds().height + (2 * shadow_)};
  }

  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    const float across = padding_.left + padding_.right;
    const float along = padding_.top + padding_.bottom;
    // Not a smallest side that is larger: the box is then no larger than its place either.
    const Size max{.width = std::min(limits_.max.width, constraints.max.width),
                   .height = std::min(limits_.max.height, constraints.max.height)};
    const Size child =
      children()[0]->Measure({.max = {.width = std::max(max.width - across, 0.0F),
                                      .height = std::max(max.height - along, 0.0F)}},
                             context);
    return {.width = std::clamp(child.width + across, limits_.min.width, limits_.max.width),
            .height = std::clamp(child.height + along, limits_.min.height, limits_.max.height)};
  }

  float OnMinWidth(LayoutContext& context) override {
    // The child of a fixed width is not asked.
    if (limits_.min.width == limits_.max.width) {
      return limits_.min.width;
    }
    return std::clamp(children()[0]->MinWidth(context) + padding_.left + padding_.right,
                      limits_.min.width, limits_.max.width);
  }

  void OnArrange(LayoutContext& context) override {
    const Rect area = Area();
    const Size room{.width = std::max(area.width - padding_.left - padding_.right, 0.0F),
                    .height = std::max(area.height - padding_.top - padding_.bottom, 0.0F)};
    Size wanted = room;
    if (horizontal_ != Align::kStretch || vertical_ != Align::kStretch) {
      wanted = children()[0]->Measure({.max = room}, context);
    }
    const Span across = PlaceIn(horizontal_, wanted.width, room.width);
    const Span down = PlaceIn(vertical_, wanted.height, room.height);
    children()[0]->Arrange({.x = area.x + padding_.left + across.start,
                            .y = area.y + padding_.top + down.start,
                            .width = across.length,
                            .height = down.length},
                           context);
  }

 private:
  // Those of BoxOptions.
  struct Sides {
    Prop<std::optional<float>> width{};
    Prop<std::optional<float>> height{};
    Prop<std::optional<float>> min_width{};
    Prop<std::optional<float>> max_width{};
    Prop<std::optional<float>> min_height{};
    Prop<std::optional<float>> max_height{};
  };
  // Of one side: the smallest length it can have, and the largest.
  struct Range {
    float min = 0;
    float max = kUnbounded;
  };

  static Range RangeOf(std::optional<float> length, std::optional<float> min,
                       std::optional<float> max) {
    Range range{.min = std::max(min.value_or(0), 0.0F)};
    range.max = std::max(max.value_or(kUnbounded), range.min);
    if (length) {
      range.min = std::clamp(*length, range.min, range.max);
      range.max = range.min;
    }
    return range;
  }

  static Constraints LimitsOf(const Sides& sides) {
    const Range width = RangeOf(sides.width.get(), sides.min_width.get(), sides.max_width.get());
    const Range height =
      RangeOf(sides.height.get(), sides.min_height.get(), sides.max_height.get());
    return {.min = {.width = width.min, .height = height.min},
            .max = {.width = width.max, .height = height.max}};
  }

  void FollowSides(Sides sides) {
    if (sides.width.is_constant() && sides.height.is_constant() && sides.min_width.is_constant() &&
        sides.max_width.is_constant() && sides.min_height.is_constant() &&
        sides.max_height.is_constant()) {
      limits_ = LimitsOf(sides);
      return;
    }
    sides_effect_.emplace([this, sides = std::move(sides)] {
      const Constraints limits = LimitsOf(sides);
      if (limits != limits_) {
        limits_ = limits;
        RequestLayout();
      }
    });
  }

  // Returns whether `point` is in the box and not cut off at a round corner.
  bool InOutline(Point point) const {
    const Rect area = Area();
    if (!Contains(area, point)) {
      return false;
    }
    const float left = point.x - area.x;
    const float top = point.y - area.y;
    const float right = area.width - left;
    const float bottom = area.height - top;
    const float largest = std::min(area.width, area.height) / 2;
    // How far the point is from the two sides that meet in the corner.
    const auto inside = [largest](float across, float down, float radius) {
      radius = std::clamp(radius, 0.0F, largest);
      return across >= radius || down >= radius ||
             std::hypot(radius - across, radius - down) <= radius;
    };
    const Corners corners = corners_.value_or(Corners::All(radius_));
    return inside(left, top, corners.top_left) && inside(right, top, corners.top_right) &&
           inside(right, bottom, corners.bottom_right) && inside(left, bottom, corners.bottom_left);
  }

  // Returns the width of the border in whole pixels, or 0 without one.
  float LineWidth(const Painter& painter) const {
    return border_ && border_width_ > 0 ? painter.Thickness(border_width_) : 0;
  }

  // Clips to what is inside of the border.
  void PushInnerClip(Painter& painter) const {
    const float line = LineWidth(painter);
    const Rect area = painter.Snapped(Area());
    const auto inner = [line](float radius) { return std::max(radius - line, 0.0F); };
    const Corners corners = corners_.value_or(Corners::All(radius_));
    painter.PushRoundClip({.x = area.x + line,
                           .y = area.y + line,
                           .width = std::max(area.width - (2 * line), 0.0F),
                           .height = std::max(area.height - (2 * line), 0.0F)},
                          Corners{.top_left = inner(corners.top_left),
                                  .top_right = inner(corners.top_right),
                                  .bottom_right = inner(corners.bottom_right),
                                  .bottom_left = inner(corners.bottom_left)});
  }

  // Lines at the same corner do not overlap, which a translucent color would show.
  void PaintBorders(Painter& painter) const {
    const Rect area = painter.Snapped(Area());
    const auto thickness = [&painter](const std::optional<BorderLine>& line, float limit) {
      return line && line->width > 0 ? std::min(painter.Thickness(line->width), limit) : 0.0F;
    };
    const auto draw = [&painter](const std::optional<BorderLine>& line, const Rect& rect) {
      if (!IsEmpty(rect)) {
        painter.DrawRect({.rect = rect, .fill = Resolve(painter.theme(), line->color)});
      }
    };
    const float top = thickness(borders_.top, area.height);
    const float bottom = thickness(borders_.bottom, area.height - top);
    const float left = thickness(borders_.left, area.width);
    const float right = thickness(borders_.right, area.width - left);
    const float inner = area.height - top - bottom;
    draw(borders_.top, {.x = area.x, .y = area.y, .width = area.width, .height = top});
    draw(borders_.bottom,
         {.x = area.x, .y = area.y + area.height - bottom, .width = area.width, .height = bottom});
    draw(borders_.left, {.x = area.x, .y = area.y + top, .width = left, .height = inner});
    draw(borders_.right,
         {.x = area.x + area.width - right, .y = area.y + top, .width = right, .height = inner});
  }

  // The part of bounds() that the box takes: one that is stretched stays within its limits.
  Rect Area() const {
    return {.x = bounds().x,
            .y = bounds().y,
            .width = std::min(limits_.max.width, bounds().width),
            .height = std::min(limits_.max.height, bounds().height)};
  }

  const float radius_;
  const std::optional<Corners> corners_;
  const float border_width_;
  const float shadow_;
  const bool fill_across_;
  const bool clip_;
  const Insets padding_;
  const Align horizontal_;
  const Align vertical_;
  Constraints limits_;
  Borders borders_;
  std::optional<ThemedColor> fill_;
  std::optional<ThemedColor> border_;
  std::optional<ThemedColor> fill_end_;
  // Last, so that they stop before what they write to is destroyed.
  std::optional<Effect> fill_effect_;
  std::optional<Effect> border_effect_;
  std::optional<Effect> fill_end_effect_;
  std::optional<Effect> borders_effect_;
  std::optional<Effect> sides_effect_;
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
