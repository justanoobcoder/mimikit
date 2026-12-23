#include "platform/wayland/scale.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "mimikit/geometry.hpp"
#include "scene/frame.hpp"

namespace mimikit {

LogicalSize ToLogicalSize(Size size) {
  const auto round = [](float length) {
    return std::max(static_cast<int32_t>(std::lround(length)), 1);
  };
  return {.width = round(size.width), .height = round(size.height)};
}

PixelSize ToPixelSize(LogicalSize size, uint32_t scale) {
  // Integers, so that exact halves do not depend on floating-point error.
  const auto apply = [scale](int32_t length) {
    const uint64_t pixels =
      ((static_cast<uint64_t>(length) * scale) + (kScaleDenominator / 2)) / kScaleDenominator;
    return std::max(static_cast<uint32_t>(pixels), uint32_t{1});
  };
  return {.width = apply(size.width), .height = apply(size.height)};
}

}  // namespace mimikit
