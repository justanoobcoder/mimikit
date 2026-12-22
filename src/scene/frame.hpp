#ifndef MIMIKIT_SCENE_FRAME_HPP_
#define MIMIKIT_SCENE_FRAME_HPP_

#include <cstdint>
#include <variant>
#include <vector>

#include "mimikit/geometry.hpp"
#include "scene/color.hpp"
#include "scene/glyph_run.hpp"

namespace mimikit {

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

// One thing to draw.
using FrameItem = std::variant<RoundedRect, GlyphRun>;

// Everything needed to draw one window once. The UI thread builds it and never touches it again,
// so the render thread reads it without a lock.
struct Frame {
  PixelSize pixel_size{};  // Size of the buffer to draw.
  float scale = 1;         // Physical pixels per logical pixel.
  Color background{};
  std::vector<FrameItem> items{};  // Logical pixels, back to front.
};

}  // namespace mimikit

#endif  // MIMIKIT_SCENE_FRAME_HPP_
