#ifndef MIMIKIT_RENDERER_GLYPH_ATLAS_HPP_
#define MIMIKIT_RENDERER_GLYPH_ATLAS_HPP_

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include "core/font_face.hpp"
#include "mimikit/error.hpp"
#include "renderer/renderer.hpp"
#include "renderer/shelf_packer.hpp"
#include "renderer/warnings.hpp"
#include "scene/bitmap.hpp"
#include "text/glyph_rasterizer.hpp"

namespace mimikit {

// Where a glyph is in the atlas, and where its bitmap goes relative to its origin.
struct AtlasGlyph {
  uint16_t x = 0;
  uint16_t y = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  int16_t left = 0;
  int16_t top = 0;
  bool color = false;  // In the color image, not the coverage image.
};

// The glyphs that have been drawn, in an image for coverage, which also holds masks such as icons,
// and one for color glyphs, shared by all targets of a renderer. An image starts small and doubles
// when it is full; at the largest size, or where a larger one cannot be made, it is emptied. Either
// way it is replaced by a new one, so that frames in flight keep the old one. Creating the atlas
// costs nothing: everything is made for the first glyph. Belongs to the render thread.
//
// This knows where everything is; the class of the graphics API that derives from it has the images
// and copies the pixels into them.
class GlyphAtlas {
 public:
  enum class State {
    kDraw,
    kSkip,      // There is nothing to draw.
    kReplaced,  // An image was replaced: what was found before in this frame is gone.
  };
  struct Found {
    State state = State::kSkip;
    AtlasGlyph glyph{};  // Set for `kDraw`.
  };

  GlyphAtlas(const GlyphAtlas&) = delete;
  GlyphAtlas& operator=(const GlyphAtlas&) = delete;
  virtual ~GlyphAtlas() = default;

  // Allows each full image to be emptied once again.
  void BeginFrame() {
    emptied_ = {};
    stuck_ = {};
  }

  // Returns whether the face has outlines; see `GlyphRasterizer::IsScalable`. True for a face that
  // cannot be read, whose glyphs `Find` then skips. Fails only if FreeType cannot start.
  std::expected<bool, Error> IsScalable(const std::shared_ptr<const FontFace>& face);

  // Looks the glyph up, rasterizing it the first time. `size_64` is in 1/64 of a physical pixel and
  // `quarter` as for `GlyphRasterizer::Rasterize`. Fails only if the atlas itself does: without
  // FreeType, or without any image for the glyph.
  std::expected<Found, Error> Find(const std::shared_ptr<const FontFace>& face, uint32_t glyph,
                                   uint32_t size_64, int quarter);

  // Looks up a `kMask` bitmap, neither of whose sides is over `kMaxGlyphSide`, copying it the
  // first time. It is in the coverage image; `left` and `top` are not used. Fails only if the atlas
  // itself does.
  std::expected<Found, Error> FindMask(const Bitmap& mask);

  AtlasStats stats() const;

 protected:
  // The pixels of one glyph or mask, on their way into an image.
  struct Copy {
    std::size_t offset = 0;  // In `pending`, a multiple of 4.
    uint32_t x = 0;
    uint32_t y = 0;
    uint32_t width = 0;
    uint32_t height = 0;
  };

  // `max_image_size` is the longest side of an image, at least `kMaxGlyphSide`. `warnings` must
  // outlive the atlas.
  GlyphAtlas(uint32_t max_image_size, Warnings& warnings)
      : max_image_size_(max_image_size), warnings_(&warnings) {}

  // What is not in the current image yet: its pixels are in `pending`, rows without padding, with
  // one byte a pixel for coverage and four for color.
  std::span<const Copy> copies(bool color) const;
  std::span<const std::byte> pending() const { return pending_; }
  // Forgets the pending copies, once they are certain to happen.
  void ClearCopies();

 private:
  struct Key {
    uint64_t face;
    uint32_t glyph;
    uint32_t size_64;
    int quarter;

    bool operator==(const Key&) const = default;
  };
  struct KeyHash {
    std::size_t operator()(const Key& key) const;
  };
  // What is in one image.
  struct Page {
    ShelfPacker packer;
    std::vector<Copy> copies{};
  };

  // Starts over with an empty image of `side`.
  std::expected<void, Error> Replace(bool color, uint32_t side);
  // Puts an empty image of `side` in place of the current one, if there is one, which frames in
  // flight may still read. After a failure the current one stays.
  virtual std::expected<void, Error> ReplaceImage(bool color, uint32_t side) = 0;

  // Packs the pixels into the image of their kind, or replaces that image if it is full. For
  // `kDraw`, `left` and `top` of the entry are left to the caller.
  std::expected<Found, Error> Place(bool color, PixelSize size, std::span<const uint8_t> pixels);
  std::expected<void, Error> CreateRasterizer();

  uint32_t max_image_size_;
  Warnings* warnings_;
  std::unique_ptr<GlyphRasterizer> rasterizer_;
  std::array<std::optional<Page>, 2> pages_;  // Coverage, color.
  std::array<bool, 2> emptied_{};             // In this frame.
  std::array<bool, 2> stuck_{};               // Could not be emptied in this frame.
  // Nothing for a glyph that cannot be rasterized, so that it is not tried again.
  std::unordered_map<Key, std::optional<AtlasGlyph>, KeyHash> glyphs_;
  std::unordered_map<uint64_t, AtlasGlyph> masks_;  // By the bitmap's id.
  std::vector<std::byte> pending_;                  // The pixels of the pending copies.
  AtlasStats stats_;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_GLYPH_ATLAS_HPP_
