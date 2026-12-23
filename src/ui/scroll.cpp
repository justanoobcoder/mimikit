#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/follow.hpp"
#include "ui/root.hpp"
#include "ui/scrolling.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// Its child is arranged as if not scrolled; the offset is applied when painting and hit testing.
class ScrollWidget : public Widget {
 public:
  ScrollWidget(Element child, ScrollOptions options) : Widget(Role::kGroup) {
    Append(std::move(child).Take());
    Follow(scrollbar_effect_, std::move(options.scrollbar),
           [this](ScrollbarMode mode) { bar_.set_mode(mode); });
  }

  Point scroll_offset() const override { return {.y = offset_}; }
  bool clips_children() const override { return true; }

  // For the keyboard to scroll what has nothing else to focus.
  bool focusable() const override { return MaxOffset() > 0 && !HasFocusable(*children()[0]); }

  Widget* HitTest(Point point) override {
    if (!Contains(bounds(), point)) {
      return nullptr;
    }
    if (bar_.Contains(point)) {
      return this;
    }
    Widget* hit = children()[0]->HitTest({.x = point.x, .y = point.y + offset_});
    return hit != nullptr ? hit : this;
  }

  bool PressMovesFocus(Point point) const override { return !bar_.Contains(point); }

  void OnPointer(const PointerEvent& event) override {
    if (const auto request = bar_.OnPointer(event)) {
      if (request->way) {
        if (Root* root = FindRoot()) {
          root->StopGlide(*this);
        }
        ScrollTo(*request->way * MaxOffset());
      }
      ScrollTo(offset_ + request->scroll);
    }
  }

  void OnHover(bool hovered) override { bar_.OnHover(hovered); }

  void OnUseChange() override { bar_.OnUseChange(); }

  bool OnScroll(Point delta) override { return ScrollTo(offset_ + delta.y); }

  bool CanScroll(float delta) const override {
    return std::abs(std::clamp(offset_ + delta, 0.0F, MaxOffset()) - offset_) > kLeastScroll;
  }

  bool OnKey(const KeyEvent& event) override {
    if (!event.pressed || HasCommandModifier(event.modifiers)) {
      return false;
    }
    if (event.key == Key::kHome || event.key == Key::kEnd) {
      return ScrollTo(event.key == Key::kHome ? 0 : MaxOffset());
    }
    const std::optional<float> distance = KeyDistance(event.key, bounds().height);
    return distance && ScrollTo(offset_ + *distance);
  }

  void OnFocusChange(bool /*focused*/, bool ring) override {
    if (ring != ring_) {
      ring_ = ring;
      RequestPaint();
    }
  }

  Rect Reveal(const Rect& area) override {
    ScrollTo(offset_ + RevealDistance(area, bounds().y + offset_, bounds().height));
    // Only the part in view is left for a Scroll around this one to show.
    return PartInView(area, bounds(), offset_);
  }

  void Paint(Painter& painter) override {
    painter.PushClip(bounds(), scroll_offset());
    Widget::Paint(painter);
    painter.PopClip();
    bar_.Paint(painter, content_height_, offset_);
    if (ring_) {
      PaintFocusRing(painter, bounds());
    }
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    return MeasureChild(constraints.max.width, context);
  }
  float OnMinWidth(LayoutContext& context) override { return children()[0]->MinWidth(context); }

  void OnArrange(LayoutContext& context) override {
    content_height_ = MeasureChild(bounds().width, context).height;
    offset_ = std::clamp(offset_, 0.0F, MaxOffset());
    children()[0]->Arrange(
      {.x = bounds().x, .y = bounds().y, .width = bounds().width, .height = content_height_},
      context);
  }

 private:
  Size MeasureChild(float width, LayoutContext& context) const {
    return children()[0]->Measure({.max = {.width = width, .height = kUnbounded}}, context);
  }

  float MaxOffset() const { return std::max(content_height_ - bounds().height, 0.0F); }

  // Returns whether there was anywhere to go.
  bool ScrollTo(float offset) {
    offset = std::clamp(offset, 0.0F, MaxOffset());
    if (offset == offset_) {
      return false;
    }
    offset_ = offset;
    bar_.OnMove();
    RequestPaint();
    return true;
  }

  float offset_ = 0;
  float content_height_ = 0;  // As last arranged.
  bool ring_ = false;
  Scrollbar bar_{*this};
  // Last, so that it stops before what it uses is destroyed.
  std::optional<Effect> scrollbar_effect_;
};

}  // namespace

Element Scroll(Element child, ScrollOptions options) {
  return Element(std::make_unique<ScrollWidget>(std::move(child), std::move(options)));
}

}  // namespace mimikit
