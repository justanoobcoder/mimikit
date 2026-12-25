#ifndef MIMIKIT_UI_ALIGN_HPP_
#define MIMIKIT_UI_ALIGN_HPP_

#include <algorithm>

#include "mimikit/widgets.hpp"

namespace mimikit {

// Returns how far from the start something goes that leaves `space`, which may be negative.
template <typename Place>  // Align or Justify.
float OffsetOf(Place place, float space) {
  if (place == Place::kCenter) {
    return space / 2;
  }
  return place == Place::kEnd ? space : 0;
}

// The part of a side of a container that a child takes.
struct Span {
  float start = 0;
  float length = 0;
};

// Places what wants to be `wanted` long in `room`, and makes it no longer than that.
inline Span PlaceIn(Align align, float wanted, float room) {
  if (align == Align::kStretch) {
    return {.length = room};
  }
  const float length = std::min(wanted, room);
  return {.start = OffsetOf(align, room - length), .length = length};
}

}  // namespace mimikit

#endif  // MIMIKIT_UI_ALIGN_HPP_
