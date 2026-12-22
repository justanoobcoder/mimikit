#ifndef MIMIKIT_RENDERER_VULKAN_GLYPH_ATLAS_HPP_
#define MIMIKIT_RENDERER_VULKAN_GLYPH_ATLAS_HPP_

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include <vulkan/vulkan.h>

#include "core/font_face.hpp"
#include "mimikit/error.hpp"
#include "renderer/shelf_packer.hpp"
#include "renderer/vulkan/device.hpp"
#include "renderer/vulkan/handle.hpp"
#include "renderer/vulkan/memory.hpp"
#include "renderer/vulkan/vulkan_renderer.hpp"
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
// when it is full; at the largest size it is emptied. Either way it is replaced by a new one, so
// that frames in flight keep the old one. Creating the atlas costs nothing: everything is made for
// the first glyph. Belongs to the render thread.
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

  // `device` must outlive the atlas.
  explicit GlyphAtlas(Device& device) : device_(&device) {}
  GlyphAtlas(const GlyphAtlas&) = delete;
  GlyphAtlas& operator=(const GlyphAtlas&) = delete;

  // Allows each full image to be emptied once again.
  void BeginFrame() { emptied_ = {}; }

  // Returns whether the face has outlines; see `GlyphRasterizer::IsScalable`. True for a face that
  // cannot be read, whose glyphs `Find` then skips. Fails only if FreeType cannot start.
  std::expected<bool, Error> IsScalable(const std::shared_ptr<const FontFace>& face);

  // Looks the glyph up, rasterizing it the first time. `size_64` is in 1/64 of a physical pixel and
  // `quarter` as for `GlyphRasterizer::Rasterize`. Fails only if the atlas itself does.
  std::expected<Found, Error> Find(const std::shared_ptr<const FontFace>& face, uint32_t glyph,
                                   uint32_t size_64, int quarter);

  // Looks up a `kMask` bitmap, neither of whose sides is over `kMaxGlyphSide`, copying it the
  // first time. It is in the coverage image; `left` and `top` are not used. Fails only if the atlas
  // itself does.
  std::expected<Found, Error> FindMask(const Bitmap& mask);

  // Records the copies of the glyphs that are not in the images yet, through `staging`, which grows
  // as needed. Outside of a rendering scope.
  std::expected<void, Error> RecordUploads(VkCommandBuffer commands, GpuBuffer& staging);
  // Forgets the pending copies, once the commands that hold them were submitted.
  void CommitUploads();

  // Valid once a glyph was found; `set` for the kind of image that glyph is in.
  VkDescriptorSetLayout set_layout() const { return set_layout_.get(); }
  VkDescriptorSet set(bool color) const { return pages_[color ? 1 : 0]->descriptor.set; }

  AtlasStats stats() const;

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
  // One image with its packer. The view goes before its image.
  struct Page {
    ShelfPacker packer;
    GpuImage image{};
    UniqueImageView view{};
    ImageSet descriptor{};
    bool initialized = false;                 // Whether the image has left the undefined layout.
    std::vector<VkBufferImageCopy> copies{};  // Pending, from `pending_`.
  };

  std::expected<std::unique_ptr<Page>, Error> CreatePage(bool color, uint32_t side);
  // Puts an empty image of `side` in place of the current one.
  std::expected<void, Error> Replace(bool color, uint32_t side);
  // Packs the pixels into the image of their kind, or replaces that image if it is full. For
  // `kDraw`, `left` and `top` of the entry are left to the caller.
  std::expected<Found, Error> Place(bool color, PixelSize size, std::span<const uint8_t> pixels);
  std::expected<void, Error> CreateRasterizer();

  Device* device_;
  std::unique_ptr<GlyphRasterizer> rasterizer_;
  UniqueDescriptorSetLayout set_layout_;
  std::array<std::unique_ptr<Page>, 2> pages_;  // Coverage, color.
  std::array<bool, 2> emptied_{};               // In this frame.
  // Nothing for a glyph that cannot be rasterized, so that it is not tried again.
  std::unordered_map<Key, std::optional<AtlasGlyph>, KeyHash> glyphs_;
  std::unordered_map<uint64_t, AtlasGlyph> masks_;  // By the bitmap's id.
  std::vector<std::byte> pending_;                  // The pixels of the pending copies.
  AtlasStats stats_;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_GLYPH_ATLAS_HPP_
