#ifndef MIMIKIT_SCENE_GLYPH_RUN_HPP_
#define MIMIKIT_SCENE_GLYPH_RUN_HPP_

#include <cstdint>
#include <memory>
#include <vector>

#include "core/font_face.hpp"
#include "mimikit/color.hpp"
#include "mimikit/geometry.hpp"

namespace mimikit {

// One glyph of a font. `position` is its origin on the baseline, relative to the run's origin.
struct Glyph {
  uint32_t id = 0;  // The index in the font, not a character.
  Point position{};

  bool operator==(const Glyph&) const = default;
};

// Glyphs of one font, size and color. Lengths are logical pixels.
struct GlyphRun {
  std::shared_ptr<const FontFace> font{};
  float size = 0;  // Pixels per em.
  Point origin{};
  Color color{};  // Color glyphs, such as emoji, only use its alpha.
  std::vector<Glyph> glyphs{};
};

}  // namespace mimikit

#endif  // MIMIKIT_SCENE_GLYPH_RUN_HPP_
