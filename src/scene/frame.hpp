#ifndef MIMIKIT_SCENE_FRAME_HPP_
#define MIMIKIT_SCENE_FRAME_HPP_

#include <cstdint>
#include <vector>

#include "mimikit/geometry.hpp"

namespace mimikit {

// An sRGB color with straight (not premultiplied) alpha; each channel is 0 to 1.
struct Color {
  float red = 0;
  float green = 0;
  float blue = 0;
  float alpha = 1;

  bool operator==(const Color&) const = default;
};

// A rectangle with antialiased round corners. The border is drawn inside `rect`, over the fill.
struct RoundedRect {
  Rect rect{};
  float radius = 0;  // Clamped to half of the shorter side.
  Color fill{};
  float border_width = 0;
  Color border_color{};
};

struct PixelSize {
  uint32_t width = 0;
  uint32_t height = 0;

  bool operator==(const PixelSize&) const = default;
};

// Everything needed to draw one window once. The UI thread builds it and never touches it again,
// so the render thread reads it without a lock.
struct Frame {
  PixelSize pixel_size{};  // Size of the buffer to draw.
  float scale = 1;         // Physical pixels per logical pixel.
  Color background{};
  std::vector<RoundedRect> rects{};  // Logical pixels, back to front.
};

}  // namespace mimikit

#endif  // MIMIKIT_SCENE_FRAME_HPP_
