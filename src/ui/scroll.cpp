#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/root.hpp"
#include "ui/scrolling.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// Its child is arranged as if not scrolled; the offset is applied when painting and hit testing.
class ScrollWidget : public Widget {
 public:
  ScrollWidget(Element child, ScrollOptions options)
      : Widget(Role::kScrollView), handle_(options.handle), side_(*this, options) {
    Append(std::move(child).Take());
    if (handle_) {
      request_effect_.emplace([this] {
        handle_->requests().get();
        if (Root* const root = FindRoot()) {
          root->StopGlide(*this);
        }
        RequestLayout();
      });
    }
    if (options.horizontal) {
      bottom_.emplace(*this, std::move(options), Axis::kHorizontal);
    }
  }

  Point scroll_offset() const override { return offset_; }
  bool clips_children() const override { return true; }

  // For the keyboard to scroll what has nothing else to focus.
  bool focusable() const override {
    const Point most = MaxOffset();
    return (most.x > 0 || most.y > 0) && !HasTabStop(*children()[0]);
  }

  Widget* HitTest(Point point) override {
    if (!Contains(bounds(), point)) {
      return nullptr;
    }
    if (OnBar(point)) {
      return this;
    }
    Widget* hit = children()[0]->HitTest({.x = point.x + offset_.x, .y = point.y + offset_.y});
    return hit != nullptr ? hit : this;
  }

  bool PressMovesFocus(Point point) const override { return !OnBar(point); }
  bool drags() const override { return side_.held() || (bottom_ && bottom_->held()); }

  void OnPointer(const PointerEvent& event) override {
    // A bar that is held has the pointer alone.
    if (!bottom_ || !bottom_->held()) {
      if (const auto request = side_.OnPointer(event)) {
        OnRequest(Axis::kVertical, *request);
      }
    }
    if (bottom_ && !side_.held()) {
      if (const auto request = bottom_->OnPointer(event)) {
        OnRequest(Axis::kHorizontal, *request);
      }
    }
  }

  void OnHover(bool hovered) override {
    side_.OnHover(hovered);
    if (bottom_) {
      bottom_->OnHover(hovered);
    }
  }

  void OnUseChange() override {
    side_.OnUseChange();
    if (bottom_) {
      bottom_->OnUseChange();
    }
  }

  bool OnScroll(Point delta) override { return ScrollBy(delta); }

  bool CanScroll(Point delta) const override {
    const Point to = Limit({.x = offset_.x + delta.x, .y = offset_.y + delta.y});
    return std::max(std::abs(to.x - offset_.x), std::abs(to.y - offset_.y)) > kLeastScroll;
  }

  bool OnKey(const KeyEvent& event) override {
    if (!event.pressed || HasCommandModifier(event.modifiers)) {
      return false;
    }
    switch (event.key) {
      case Key::kHome:
        return ScrollBy({.y = -offset_.y});
      case Key::kEnd:
        return ScrollBy({.y = MaxOffset().y - offset_.y});
      case Key::kLeft:
        return ScrollBy({.x = -style::kScrollLine});
      case Key::kRight:
        return ScrollBy({.x = style::kScrollLine});
      default:
        break;
    }
    const std::optional<float> distance = KeyDistance(event.key, bounds().height);
    return distance && ScrollBy({.y = *distance});
  }

  void OnFocusChange(bool /*focused*/, bool ring) override {
    if (ring != ring_) {
      ring_ = ring;
      RequestPaint();
    }
  }

  Rect Reveal(const Rect& area) override {
    const Point from{.x = bounds().x + offset_.x, .y = bounds().y + offset_.y};
    // Along the other axis, a rectangle is the same with its sides swapped.
    const Rect turned{.y = area.x, .height = area.width};
    ScrollBy({.x = bottom_ ? RevealDistance(turned, from.x, bounds().width) : 0,
              .y = RevealDistance(area, from.y, bounds().height)});
    // Only the part in view is left for a Scroll around this one to show.
    Rect seen = PartInView(area, bounds(), offset_.y);
    if (bottom_) {
      const Rect side = PartInView(turned, {.y = bounds().x, .height = bounds().width}, offset_.x);
      seen.x = side.y;
      seen.width = side.height;
    }
    return seen;
  }

  void Paint(Painter& painter) override {
    painter.PushClip(bounds(), offset_);
    Widget::Paint(painter);
    painter.PopClip();
    if (bottom_) {
      const Point most = MaxOffset();
      const bool both = most.x > 0 && most.y > 0 && side_.mode() != ScrollbarMode::kHidden;
      side_.set_crossed(both);
      bottom_->set_crossed(both);
      bottom_->Paint(painter, content_.width, offset_.x);
    }
    side_.Paint(painter, content_.height, offset_.y);
    if (ring_) {
      PaintFocusRing(painter, bounds());
    }
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    return ContentIn(constraints.max.width, context);
  }

  float OnMinWidth(LayoutContext& context) override {
    return bottom_ ? 0 : children()[0]->MinWidth(context);
  }

  void OnArrange(LayoutContext& context) override {
    content_ = ContentIn(bounds().width, context);
    content_.width = std::max(bottom_ ? content_.width : 0, bounds().width);
    content_.height = std::max(content_.height, bounds().height);
    if (const std::optional<Point> wanted = handle_ ? handle_->TakeRequest() : std::nullopt) {
      const auto distance = [](float to, float from) { return std::isnan(to) ? 0 : to - from; };
      ScrollBy({.x = distance(wanted->x, offset_.x), .y = distance(wanted->y, offset_.y)});
    }
    offset_ = Limit(offset_);
    if (handle_) {
      handle_->SetPosition(offset_);
    }
    children()[0]->Arrange(
      {.x = bounds().x, .y = bounds().y, .width = content_.width, .height = content_.height},
      context);
  }

 private:
  // Returns the size of the child in a view of this width.
  Size ContentIn(float width, LayoutContext& context) const {
    if (bottom_) {
      const float wanted = MeasureChild(kUnbounded, context).width;
      if (wanted > width || !std::isfinite(width)) {
        // Not the height without a limit: a Percent or a Table gives a part of this width to a
        // text, which may wrap in that.
        return {.width = wanted, .height = MeasureChild(wanted, context).height};
      }
    }
    return MeasureChild(width, context);
  }

  Size MeasureChild(float width, LayoutContext& context) const {
    return children()[0]->Measure({.max = {.width = width, .height = kUnbounded}}, context);
  }

  bool OnBar(Point point) const {
    return side_.Contains(point) || (bottom_ && bottom_->Contains(point));
  }

  Point MaxOffset() const {
    // What rounding left over is nothing to scroll.
    const auto beyond = [](float content, float view) {
      return content > view + style::kFitTolerance ? content - view : 0.0F;
    };
    return {.x = beyond(content_.width, bounds().width),
            .y = beyond(content_.height, bounds().height)};
  }

  Point Limit(Point offset) const {
    const Point most = MaxOffset();
    return {.x = std::clamp(offset.x, 0.0F, most.x), .y = std::clamp(offset.y, 0.0F, most.y)};
  }

  // Returns whether there was anywhere to go.
  bool ScrollBy(Point delta) {
    const Point to = Limit({.x = offset_.x + delta.x, .y = offset_.y + delta.y});
    if (to == offset_) {
      return false;
    }
    if (to.y != offset_.y) {
      side_.OnMove();
    }
    if (to.x != offset_.x) {
      bottom_->OnMove();
    }
    offset_ = to;
    if (handle_) {
      handle_->SetPosition(offset_);
    }
    RequestPaint();
    return true;
  }

  void OnRequest(Axis axis, const Scrollbar::Request& request) {
    const bool vertical = axis == Axis::kVertical;
    if (request.way) {
      if (Root* root = FindRoot()) {
        root->StopGlide(*this);
      }
      const Point most = MaxOffset();
      ScrollBy(vertical ? Point{.y = (*request.way * most.y) - offset_.y}
                        : Point{.x = (*request.way * most.x) - offset_.x});
    }
    ScrollBy(vertical ? Point{.y = request.scroll} : Point{.x = request.scroll});
  }

  Point offset_{};
  Size content_{};  // As last arranged.
  bool ring_ = false;
  const std::optional<ScrollHandle> handle_;
  Scrollbar side_;
  std::optional<Scrollbar> bottom_;  // Only if it scrolls to the side.
  // Last, so that it stops before what it uses is destroyed.
  std::optional<Effect> request_effect_;
};

}  // namespace

Element Scroll(Element child, ScrollOptions options) {
  return Element(std::make_unique<ScrollWidget>(std::move(child), std::move(options)));
}

}  // namespace mimikit
