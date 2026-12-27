#ifndef MIMIKIT_UI_PICTURE_PLACE_HPP_
#define MIMIKIT_UI_PICTURE_PLACE_HPP_

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/pixel_size.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/widgets.hpp"
#include "ui/align.hpp"

namespace mimikit {

// Returns where a picture of `natural` size, which is not empty, goes in `bounds`. For kCover and
// kOwnSize that may reach past them. `zoom` is only for kOwnSize.
inline Rect PlacePicture(const Rect& bounds, PixelSize natural, Fit fit, float zoom,
                         Align horizontal, Align vertical) {
  if (fit == Fit::kFill) {
    return bounds;
  }
  const float across = bounds.width / static_cast<float>(natural.width);
  const float down = bounds.height / static_cast<float>(natural.height);
  float factor = zoom;
  if (fit != Fit::kOwnSize) {
    factor = fit == Fit::kContain ? std::min(across, down) : std::max(across, down);
  }
  const Size size{.width = static_cast<float>(natural.width) * factor,
                  .height = static_cast<float>(natural.height) * factor};
  return {.x = bounds.x + OffsetOf(horizontal, bounds.width - size.width),
          .y = bounds.y + OffsetOf(vertical, bounds.height - size.height),
          .width = size.width,
          .height = size.height};
}

// Returns the physical pixels of a `rect` that is on whole ones.
inline PixelSize PhysicalSize(const Rect& rect, float scale) {
  return {.width = static_cast<uint32_t>(std::lround(rect.width * scale)),
          .height = static_cast<uint32_t>(std::lround(rect.height * scale))};
}

}  // namespace mimikit

#endif  // MIMIKIT_UI_PICTURE_PLACE_HPP_
