#ifndef MIMIKIT_PLATFORM_WAYLAND_SCALE_HPP_
#define MIMIKIT_PLATFORM_WAYLAND_SCALE_HPP_

#include <cstdint>

#include "mimikit/geometry.hpp"
#include "scene/frame.hpp"

namespace mimikit {

// A surface size as xdg-shell and viewporter count it: whole logical pixels.
struct LogicalSize {
  int32_t width = 1;
  int32_t height = 1;

  bool operator==(const LogicalSize&) const = default;
};

// wp_fractional_scale_v1 sends a scale as the numerator of a fraction with this denominator.
inline constexpr uint32_t kScaleDenominator = 120;

// Rounds `size` to whole pixels, at least 1x1.
LogicalSize ToLogicalSize(Size size);

// Returns the buffer size for a toplevel of `size` at `scale` / `kScaleDenominator`, rounded half
// away from zero as fractional-scale-v1 requires, at least 1x1.
PixelSize ToPixelSize(LogicalSize size, uint32_t scale);

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_WAYLAND_SCALE_HPP_
