#ifndef MIMIKIT_RENDERER_DRAW_LIST_HPP_
#define MIMIKIT_RENDERER_DRAW_LIST_HPP_

#include <array>
#include <cstdint>
#include <expected>
#include <memory>
#include <vector>

#include "mimikit/color.hpp"
#include "mimikit/error.hpp"
#include "scene/bitmap.hpp"
#include "scene/frame.hpp"

namespace mimikit {

class GlyphAtlas;

// The textures of the pictures that are drawn on their own, one for each bitmap.
class PictureTextures {
 public:
  PictureTextures() = default;
  PictureTextures(const PictureTextures&) = delete;
  PictureTextures& operator=(const PictureTextures&) = delete;
  virtual ~PictureTextures() = default;

  // Returns whether `bitmap` has a texture, making it the first time. False for an empty bitmap,
  // and for one whose texture cannot be made: too large for the device, or out of memory, which the
  // next call tries again.
  virtual bool Find(const std::shared_ptr<const Bitmap>& bitmap) = 0;
};

// An area of whole physical pixels inside a frame, from its top left corner.
struct PixelArea {
  uint32_t x = 0;
  uint32_t y = 0;
  uint32_t width = 0;
  uint32_t height = 0;

  bool operator==(const PixelArea&) const = default;
};

// One rectangle as the shaders read it: physical pixels, premultiplied colors.
struct RectInstance {
  std::array<float, 4> rect;  // x, y, width, height
  std::array<float, 4> fill;
  std::array<float, 4> border_color;
  std::array<float, 4> radii;     // top left, top right, bottom right, bottom left
  std::array<float, 4> fill_end;  // At the bottom or the right; `fill` is at the other side.
  float border_width;
  float fill_across;  // 1 for a fill that goes to the right, 0 for one that goes down.
  float blur;         // How far the edge fades to each side; 0 for a sharp one.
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

// One picture with a texture of its own, as the shaders read it.
struct PictureInstance {
  std::array<float, 2> position;  // Top left, whole physical pixels.
  std::array<float, 2> size;
  std::array<float, 4> tint;  // Multiplies the texture.
  std::array<float, 4> clip;  // x, y, width, height of the rounded rectangle that cuts it.
  float radius;               // Of its corners; 0 to cut nothing.
};

// A mask that is in the glyph atlas is a coverage glyph.
enum class DrawBatchKind { kRect, kStroke, kCoverageGlyph, kColorGlyph, kPicture };

// Neighbouring instances of one kind, clip and texture, drawn with one call.
struct DrawBatch {
  DrawBatchKind kind = DrawBatchKind::kRect;
  uint32_t first = 0;  // In `rects`, `strokes`, `glyphs` or `pictures`, depending on `kind`.
  uint32_t count = 0;
  PixelArea scissor{};   // Never empty.
  uint64_t picture = 0;  // The id of the bitmap whose texture is drawn, for `kPicture`.
};

// A frame as instances, with the batches back to front.
struct DrawList {
  std::vector<RectInstance> rects{};
  std::vector<StrokeInstance> strokes{};
  std::vector<GlyphInstance> glyphs{};
  std::vector<PictureInstance> pictures{};
  std::vector<DrawBatch> batches{};
};

// Returns `color` with its channels multiplied by its alpha.
std::array<float, 4> Premultiply(const Color& color);

// Replaces `list` with the instances of the frame, dropping what is outside of it or of the clip,
// puts the glyphs and masks they need into `atlas`, and the textures of other pictures into
// `textures`. Fails only if the atlas itself does; a glyph or picture that cannot be drawn is left
// out.
std::expected<void, Error> BuildDrawList(const Frame& frame, GlyphAtlas& atlas,
                                         PictureTextures& textures, DrawList& list);

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_DRAW_LIST_HPP_
