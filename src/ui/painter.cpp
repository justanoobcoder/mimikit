#include "ui/painter.hpp"

#include <cmath>
#include <utility>

namespace mimikit {

void Painter::PushClip(const Rect& area, Point offset) {
  const State& outer = states_.back();
  const State inner{
    .clip = Intersect(Shown(area), outer.clip),
    .offset = {.x = outer.offset.x + Snap(offset.x), .y = outer.offset.y + Snap(offset.y)}};
  states_.push_back(inner);
  frame_.items.emplace_back(SetClip{.rect = inner.clip});
}

void Painter::PopClip() {
  states_.pop_back();
  SetClip outer;
  if (states_.size() > 1) {
    outer.rect = states_.back().clip;
  }
  frame_.items.emplace_back(outer);
}

bool Painter::Visible(const Rect& rect) const {
  return !IsEmpty(Intersect(Shown(rect), states_.back().clip));
}

void Painter::DrawRect(RoundedRect rect) {
  const Rect from = Shown(rect.rect);
  const float left = Snap(from.x);
  const float top = Snap(from.y);
  rect.rect = {.x = left,
               .y = top,
               .width = Snap(from.x + from.width) - left,
               .height = Snap(from.y + from.height) - top};
  frame_.items.emplace_back(rect);
}

void Painter::DrawText(const TextLayout& layout, Point origin, Color color) {
  const Point offset = states_.back().offset;
  const Point shown{.x = origin.x - offset.x, .y = origin.y - offset.y};
  for (GlyphRun& run : layout.GlyphRuns(shown, color)) {
    frame_.items.emplace_back(std::move(run));
  }
}

Rect Painter::Shown(const Rect& rect) const {
  const Point offset = states_.back().offset;
  return {
    .x = rect.x - offset.x, .y = rect.y - offset.y, .width = rect.width, .height = rect.height};
}

float Painter::Snap(float length) const { return std::round(length * frame_.scale) / frame_.scale; }

}  // namespace mimikit
