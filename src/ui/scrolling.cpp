#include "ui/scrolling.hpp"

#include <algorithm>
#include <memory>

#include "ui/style.hpp"

namespace mimikit {

bool HasFocusable(const Widget& widget) {
  return widget.focusable() ||
         std::ranges::any_of(widget.children(), [](const std::unique_ptr<Widget>& child) {
           return HasFocusable(*child);
         });
}

float RevealDistance(const Rect& area, float top, float height) {
  // How far the edges of the area are below those of the view. Both of one sign means that there is
  // something to gain, by the smaller of the two.
  const float above = area.y - top;
  const float below = above + area.height - height;
  if (above < 0 && below < 0) {
    return std::max(above, below);
  }
  if (above > 0 && below > 0) {
    return std::min(above, below);
  }
  return 0;
}

Rect PartInView(const Rect& area, const Rect& bounds, float offset) {
  const float shown = std::max(area.y - offset, bounds.y);
  const float end = std::min(area.y - offset + area.height, bounds.y + bounds.height);
  return {.x = area.x, .y = shown, .width = area.width, .height = std::max(end - shown, 0.0F)};
}

void PaintScrollIndicator(Painter& painter, const Rect& bounds, float height, float offset) {
  const float hidden = height - bounds.height;
  if (hidden <= 0) {
    return;
  }
  const float track = std::max(bounds.height - (2 * style::kScrollbarMargin), 0.0F);
  const float length =
    std::min(std::max(track * bounds.height / height, style::kScrollbarMinLength), track);
  painter.DrawRect(
    {.rect = {.x = bounds.x + bounds.width - style::kScrollbarMargin - style::kScrollbarWidth,
              .y = bounds.y + style::kScrollbarMargin + ((track - length) * offset / hidden),
              .width = style::kScrollbarWidth,
              .height = length},
     .radius = style::kScrollbarWidth / 2,
     .fill = painter.theme().scrollbar});
}

}  // namespace mimikit
