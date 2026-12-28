#ifndef MIMIKIT_SCENE_FRAME_HPP_
#define MIMIKIT_SCENE_FRAME_HPP_

#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include "core/pixel_size.hpp"
#include "mimikit/color.hpp"
#include "mimikit/geometry.hpp"
#include "scene/bitmap.hpp"
#include "scene/glyph_run.hpp"

namespace mimikit {

// A rectangle with antialiased round corners. The border is drawn inside `rect`, over the fill.
// With a `blur` it is a shadow.
struct RoundedRect {
  Rect rect{};
  float radius = 0;  // Clamped to half of the shorter side.
  Color fill{.alpha = 0};
  float border_width = 0;
  Color border_color{};
  // With it, the fill goes evenly from `fill` at the top of `rect` to this color at the bottom, or
  // from the left to the right.
  std::optional<Color> fill_end{};
  bool fill_across = false;  // From the left to the right.
  // A radius for each corner, in place of `radius`, clamped likewise.
  std::optional<Corners> corners{};
  // The fill fades out from this far inside the outline to as far outside, without a
  // border or a gradient.
  float blur = 0;
};

// A straight line with round ends, antialiased over one physical pixel. Without a length it is a
// dot. Strokes that share an end overlap there, which a translucent color shows.
struct Stroke {
  Point from{};
  Point to{};
  float width = 1;
  Color color{};
};

// Cuts what it belongs to off at the round corners of `rect`, antialiased as a RoundedRect is.
// Without a radius it cuts nothing, whatever `rect` is.
struct RoundedClip {
  Rect rect{};
  float radius = 0;  // Clamped to half of the shorter side.
};

// A bitmap stretched over `rect`, smoothly. A mask is filled with `color`; a color image is drawn
// as it is and only uses the alpha of it.
struct Picture {
  std::shared_ptr<const Bitmap> bitmap{};
  Rect rect{};
  Color color{};
  RoundedClip clip{};
};

// Limits the items after it to `rect`, whose edges are rounded to physical pixels, until the next
// SetClip. It replaces the clip before it rather than narrowing it; without a `rect`, it ends it.
struct SetClip {
  // A box whose edges are rounded likewise, with a radius for each corner, each clamped to half of
  // the shorter side.
  struct Round {
    Rect rect{};
    Corners corners{};

    bool operator==(const Round&) const = default;
  };

  std::optional<Rect> rect{};
  // Also cuts the items off at these corners, antialiased. The edges of it are left to `rect`,
  // which is no larger.
  std::optional<Round> round{};
};

// The items until the matching GroupEnd are drawn as one: what covers something in the group does
// so also where the whole of it is translucent. They stay within the clip there is at the start.
// Groups may be in each other. Costs the renderer an image as large as the frame, so it is for what
// is about to change, such as while something fades.
struct GroupStart {
  float opacity = 1;
};
struct GroupEnd {};

// One thing to draw, or how what follows is drawn.
using FrameItem =
  std::variant<RoundedRect, Stroke, GlyphRun, Picture, SetClip, GroupStart, GroupEnd>;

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
