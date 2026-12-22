#include "mimikit/geometry.hpp"

#include <algorithm>

namespace mimikit {

bool IsEmpty(const Rect& rect) { return rect.width <= 0 || rect.height <= 0; }

bool Contains(const Rect& rect, Point point) {
  return point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y &&
         point.y < rect.y + rect.height;
}

Rect Intersect(const Rect& a, const Rect& b) {
  const float left = std::max(a.x, b.x);
  const float top = std::max(a.y, b.y);
  const float right = std::min(a.x + a.width, b.x + b.width);
  const float bottom = std::min(a.y + a.height, b.y + b.height);
  if (right <= left || bottom <= top) {
    return {};
  }
  return {.x = left, .y = top, .width = right - left, .height = bottom - top};
}

Rect Unite(const Rect& a, const Rect& b) {
  if (IsEmpty(a)) {
    return IsEmpty(b) ? Rect{} : b;
  }
  if (IsEmpty(b)) {
    return a;
  }
  const float left = std::min(a.x, b.x);
  const float top = std::min(a.y, b.y);
  const float right = std::max(a.x + a.width, b.x + b.width);
  const float bottom = std::max(a.y + a.height, b.y + b.height);
  return {.x = left, .y = top, .width = right - left, .height = bottom - top};
}

}  // namespace mimikit
