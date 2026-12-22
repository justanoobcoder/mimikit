#include "ui/painter.hpp"

#include <cmath>
#include <utility>

namespace mimikit {

void Painter::DrawRect(RoundedRect rect) {
  const float scale = frame_.scale;
  const auto snap = [scale](float edge) { return std::round(edge * scale) / scale; };
  const Rect& from = rect.rect;
  const float left = snap(from.x);
  const float top = snap(from.y);
  rect.rect = {.x = left,
               .y = top,
               .width = snap(from.x + from.width) - left,
               .height = snap(from.y + from.height) - top};
  frame_.items.emplace_back(rect);
}

void Painter::DrawText(const TextLayout& layout, Point origin, Color color) {
  for (GlyphRun& run : layout.GlyphRuns(origin, color)) {
    frame_.items.emplace_back(std::move(run));
  }
}

}  // namespace mimikit
