#ifndef MIMIKIT_RENDERER_VULKAN_VULKAN_ATLAS_HPP_
#define MIMIKIT_RENDERER_VULKAN_VULKAN_ATLAS_HPP_

#include <array>
#include <cstdint>
#include <expected>
#include <memory>

#include <vulkan/vulkan.h>

#include "mimikit/error.hpp"
#include "renderer/glyph_atlas.hpp"
#include "renderer/vulkan/device.hpp"
#include "renderer/vulkan/handle.hpp"
#include "renderer/vulkan/memory.hpp"

namespace mimikit {

// The images of a glyph atlas, and the copies into them.
class VulkanAtlas final : public GlyphAtlas {
 public:
  // `device` must outlive the atlas.
  explicit VulkanAtlas(Device& device)
      : GlyphAtlas(device.max_image_size(), device.warnings()), device_(&device) {}

  // Records the copies of the glyphs that are not in the images yet, through `staging`, which grows
  // as needed. Outside of a rendering scope.
  std::expected<void, Error> RecordUploads(VkCommandBuffer commands, GpuBuffer& staging);
  // Forgets the pending copies, once the commands that hold them were submitted.
  void CommitUploads();

  // Valid once a glyph was found; `set` for the kind of image that glyph is in.
  VkDescriptorSetLayout set_layout() const { return set_layout_.get(); }
  VkDescriptorSet set(bool color) const { return images_[color ? 1 : 0]->descriptor.set; }

 private:
  // The view goes before its image.
  struct Image {
    GpuImage image{};
    UniqueImageView view{};
    ImageSet descriptor{};
    bool initialized = false;  // Whether it has left the undefined layout.
  };

  std::expected<void, Error> ReplaceImage(bool color, uint32_t side) override;
  std::expected<std::unique_ptr<Image>, Error> CreateImage(bool color, uint32_t side);

  Device* device_;
  UniqueDescriptorSetLayout set_layout_;
  std::array<std::unique_ptr<Image>, 2> images_;  // Coverage, color.
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_VULKAN_ATLAS_HPP_
