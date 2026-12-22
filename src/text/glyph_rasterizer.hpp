#ifndef MIMIKIT_TEXT_GLYPH_RASTERIZER_HPP_
#define MIMIKIT_TEXT_GLYPH_RASTERIZER_HPP_

#include <cstdint>
#include <expected>
#include <memory>
#include <vector>

#include "mimikit/error.hpp"
#include "scene/frame.hpp"
#include "text/font_face.hpp"

namespace mimikit {

// The longest side of a glyph bitmap. Larger glyphs are not drawn, which bounds the memory that a
// huge font size can take.
inline constexpr uint32_t kMaxGlyphSide = 1024;

// A glyph as pixels, rows from the top without padding.
struct GlyphBitmap {
  PixelSize size{};  // Zero for a glyph that shows nothing, such as a space.
  int left = 0;      // From the glyph's origin on the baseline to the left edge.
  int top = 0;       // From the baseline to the top edge; negative above the baseline.
  bool color = false;
  // One byte of coverage per pixel, or premultiplied RGBA if `color`.
  std::vector<uint8_t> pixels{};
};

// Turns glyphs into bitmaps with FreeType, with grayscale antialiasing and without hinting. It
// keeps every face it has opened. Not thread-safe: the render thread owns it.
class GlyphRasterizer {
 public:
  static std::expected<std::unique_ptr<GlyphRasterizer>, Error> Create();
  GlyphRasterizer(const GlyphRasterizer&) = delete;
  GlyphRasterizer& operator=(const GlyphRasterizer&) = delete;
  ~GlyphRasterizer();

  // Returns whether the face has outlines. Without them it has bitmaps in fixed sizes, which are
  // only scaled, so they have no subpixel positions.
  std::expected<bool, Error> IsScalable(const std::shared_ptr<const FontFace>& face);

  // Rasterizes the glyph at `size` physical pixels per em. `quarter` is the horizontal subpixel
  // position of the origin, 0 to 3 quarters of a pixel. Fails for a face that FreeType cannot read
  // and for a glyph with a side longer than `kMaxGlyphSide`.
  std::expected<GlyphBitmap, Error> Rasterize(const std::shared_ptr<const FontFace>& face,
                                              uint32_t glyph, float size, int quarter);

  // Closes the faces that nothing else holds any more, which releases their data.
  void ForgetUnused();

 private:
  struct Impl;

  explicit GlyphRasterizer(std::unique_ptr<Impl> impl);

  std::unique_ptr<Impl> impl_;
};

}  // namespace mimikit

#endif  // MIMIKIT_TEXT_GLYPH_RASTERIZER_HPP_
