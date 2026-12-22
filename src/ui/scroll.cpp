#include <algorithm>
#include <memory>
#include <utility>

#include "core/input.hpp"
#include "mimikit/widgets.hpp"
#include "ui/scrolling.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// Its child is arranged as if not scrolled; the offset is applied when painting and hit testing.
class ScrollWidget : public Widget {
 public:
  explicit ScrollWidget(Element child) : Widget(Role::kGroup) { Append(std::move(child).Take()); }

  Point scroll_offset() const override { return {.y = offset_}; }
  bool clips_children() const override { return true; }

  // For the keyboard to scroll what has nothing else to focus.
  bool focusable() const override { return MaxOffset() > 0 && !HasFocusable(*children()[0]); }

  Widget* HitTest(Point point) override {
    if (!Contains(bounds(), point)) {
      return nullptr;
    }
    Widget* hit = children()[0]->HitTest({.x = point.x, .y = point.y + offset_});
    return hit != nullptr ? hit : this;
  }

  bool OnScroll(Point delta) override { return ScrollTo(offset_ + delta.y); }

  bool OnKey(const KeyEvent& event) override {
    if (!event.pressed || HasCommandModifier(event.modifiers)) {
      return false;
    }
    const float page = std::max(bounds().height - style::kScrollLine, style::kScrollLine);
    switch (event.key) {
      case Key::kUp:
        return ScrollTo(offset_ - style::kScrollLine);
      case Key::kDown:
        return ScrollTo(offset_ + style::kScrollLine);
      case Key::kPageUp:
        return ScrollTo(offset_ - page);
      case Key::kPageDown:
        return ScrollTo(offset_ + page);
      case Key::kHome:
        return ScrollTo(0);
      case Key::kEnd:
        return ScrollTo(MaxOffset());
      default:
        return false;
    }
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
    PaintScrollIndicator(painter, bounds(), content_height_, offset_);
    if (ring_) {
      painter.DrawRect({.rect = bounds(),
                        .border_width = style::kRingWidth,
                        .border_color = painter.theme().ring});
    }
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    return MeasureChild(constraints.max.width, context);
  }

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
    RequestPaint();
    return true;
  }

  float offset_ = 0;
  float content_height_ = 0;  // As last arranged.
  bool ring_ = false;
};

}  // namespace

Element Scroll(Element child) { return Element(std::make_unique<ScrollWidget>(std::move(child))); }

}  // namespace mimikit
