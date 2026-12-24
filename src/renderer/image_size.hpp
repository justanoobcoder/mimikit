#ifndef MIMIKIT_RENDERER_IMAGE_SIZE_HPP_
#define MIMIKIT_RENDERER_IMAGE_SIZE_HPP_

#include <cstdint>
#include <expected>
#include <string>

#include "core/pixel_size.hpp"
#include "mimikit/error.hpp"

namespace mimikit {

// Fails if an image of this size cannot exist on a device whose images have sides of at most
// `max_side`.
inline std::expected<void, Error> CheckImageSize(PixelSize size, uint32_t max_side) {
  if (size.width == 0 || size.height == 0 || size.width > max_side || size.height > max_side) {
    return std::unexpected(Error{"cannot draw " + std::to_string(size.width) + "x" +
                                 std::to_string(size.height) + " pixels"});
  }
  return {};
}

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_IMAGE_SIZE_HPP_
