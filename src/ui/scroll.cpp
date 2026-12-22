#include <algorithm>
#include <memory>
#include <utility>

#include "core/input.hpp"
#include "mimikit/widgets.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

bool HasFocusable(const Widget& widget) {
  return widget.focusable() ||
         std::ranges::any_of(widget.children(), [](const std::unique_ptr<Widget>& child) {
           return HasFocusable(*child);
         });
}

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
    const KeyModifiers& held = event.modifiers;
    if (!event.pressed || held.control || held.alt || held.super) {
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
    // How far the edges of the area are below those of the view. Both of one sign means that there
    // is something to gain, by the smaller of the two.
    const float top = area.y - (bounds().y + offset_);
    const float bottom = top + area.height - bounds().height;
    if (top < 0 && bottom < 0) {
      ScrollTo(offset_ + std::max(top, bottom));
    } else if (top > 0 && bottom > 0) {
      ScrollTo(offset_ + std::min(top, bottom));
    }
    // Only the part in view is left for a Scroll around this one to show.
    const float shown = std::max(area.y - offset_, bounds().y);
    const float end = std::min(area.y - offset_ + area.height, bounds().y + bounds().height);
    return {.x = area.x, .y = shown, .width = area.width, .height = std::max(end - shown, 0.0F)};
  }

  void Paint(Painter& painter) override {
    painter.PushClip(bounds(), scroll_offset());
    Widget::Paint(painter);
    painter.PopClip();
    if (MaxOffset() > 0) {
      PaintIndicator(painter);
    }
    if (ring_) {
      painter.DrawRect(
        {.rect = bounds(), .border_width = style::kRingWidth, .border_color = style::kRingColor});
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

  void PaintIndicator(Painter& painter) const {
    const float track = std::max(bounds().height - (2 * style::kScrollbarMargin), 0.0F);
    const float length = std::min(
      std::max(track * bounds().height / content_height_, style::kScrollbarMinLength), track);
    painter.DrawRect(
      {.rect = {.x = bounds().x + bounds().width - style::kScrollbarMargin - style::kScrollbarWidth,
                .y =
                  bounds().y + style::kScrollbarMargin + ((track - length) * offset_ / MaxOffset()),
                .width = style::kScrollbarWidth,
                .height = length},
       .radius = style::kScrollbarWidth / 2,
       .fill = style::kScrollbarColor});
  }

  float offset_ = 0;
  float content_height_ = 0;  // As last arranged.
  bool ring_ = false;
};

}  // namespace

Element Scroll(Element child) { return Element(std::make_unique<ScrollWidget>(std::move(child))); }

}  // namespace mimikit
