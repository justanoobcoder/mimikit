#ifndef MIMIKIT_CORE_PIXEL_SIZE_HPP_
#define MIMIKIT_CORE_PIXEL_SIZE_HPP_

#include <cstdint>

namespace mimikit {

// A size in physical pixels.
struct PixelSize {
  uint32_t width = 0;
  uint32_t height = 0;

  bool operator==(const PixelSize&) const = default;
};

}  // namespace mimikit

#endif  // MIMIKIT_CORE_PIXEL_SIZE_HPP_
