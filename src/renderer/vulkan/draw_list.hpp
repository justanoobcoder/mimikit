#ifndef MIMIKIT_RENDERER_VULKAN_DRAW_LIST_HPP_
#define MIMIKIT_RENDERER_VULKAN_DRAW_LIST_HPP_

#include <array>
#include <cstdint>
#include <expected>
#include <vector>

#include <vulkan/vulkan.h>

#include "mimikit/color.hpp"
#include "mimikit/error.hpp"
#include "scene/frame.hpp"

namespace mimikit {

class GlyphAtlas;

// One rectangle as the shaders read it: physical pixels, premultiplied colors.
struct RectInstance {
  std::array<float, 4> rect;  // x, y, width, height
  std::array<float, 4> fill;
  std::array<float, 4> border_color;
  std::array<float, 2> shape;  // radius, border width
};

// One stroke as the shaders read it: physical pixels, a premultiplied color.
struct StrokeInstance {
  std::array<float, 4> ends;  // from x, y, to x, y
  std::array<float, 4> color;
  float radius;  // Half of the width.
};

// One glyph as the shaders read it: whole physical pixels and atlas texels.
struct GlyphInstance {
  std::array<float, 2> position;  // Top left.
  std::array<float, 2> size;
  std::array<float, 2> texel;  // Top left in the atlas.
  std::array<float, 4> tint;   // Multiplies the texel.
};

enum class DrawBatchKind { kRect, kStroke, kCoverageGlyph, kColorGlyph };

// Neighbouring instances of one kind and clip, drawn with one call.
struct DrawBatch {
  DrawBatchKind kind = DrawBatchKind::kRect;
  uint32_t first = 0;  // In `rects`, `strokes` or `glyphs`, depending on `kind`.
  uint32_t count = 0;
  VkRect2D scissor{};  // Physical pixels inside the frame, never empty.
};

// A frame as instances, with the batches back to front.
struct DrawList {
  std::vector<RectInstance> rects{};
  std::vector<StrokeInstance> strokes{};
  std::vector<GlyphInstance> glyphs{};
  std::vector<DrawBatch> batches{};
};

// Returns `color` with its channels multiplied by its alpha.
std::array<float, 4> Premultiply(const Color& color);

// Replaces `list` with the instances of the frame, dropping what is outside of it or of the clip,
// and puts the glyphs they need into `atlas`. Fails only if the atlas itself does; a glyph that
// cannot be drawn is left out.
std::expected<void, Error> BuildDrawList(const Frame& frame, GlyphAtlas& atlas, DrawList& list);

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_DRAW_LIST_HPP_
