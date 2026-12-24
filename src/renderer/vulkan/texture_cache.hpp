#ifndef MIMIKIT_RENDERER_VULKAN_TEXTURE_CACHE_HPP_
#define MIMIKIT_RENDERER_VULKAN_TEXTURE_CACHE_HPP_

#include <cstdint>
#include <expected>
#include <memory>
#include <unordered_map>
#include <vector>

#include <vulkan/vulkan.h>

#include "mimikit/error.hpp"
#include "renderer/draw_list.hpp"
#include "renderer/vulkan/device.hpp"
#include "renderer/vulkan/handle.hpp"
#include "renderer/vulkan/memory.hpp"
#include "renderer/vulkan/vulkan_renderer.hpp"
#include "scene/bitmap.hpp"

namespace mimikit {

// One texture for each bitmap that is drawn on its own, shared by all targets of a renderer and
// kept while somebody else holds the bitmap. Creating the cache costs nothing: everything is made
// for the first texture. Belongs to the render thread.
class TextureCache final : public PictureTextures {
 public:
  // `device` must outlive the cache.
  explicit TextureCache(Device& device) : device_(&device) {}

  // Hands the textures of the bitmaps that are gone to the deletion queue. Not between `Find` and
  // the submission of what was found.
  void Collect();

  // Destroys what the GPU is done with: the copies of the pixels on their way to the textures, and
  // the textures of the bitmaps that are gone. Waits for the GPU first if that frees much memory.
  // Like `Collect`, not between `Find` and the submission.
  void ReleaseUnused();

  bool Find(const std::shared_ptr<const Bitmap>& bitmap) override;

  // Returns the set that reads the texture of a bitmap that was found, by its id.
  VkDescriptorSet set(uint64_t bitmap) const {
    return entries_.find(bitmap)->second.texture.descriptor.set;
  }

  // Records the copies to the textures that are still empty. Outside of a rendering scope, and
  // before the commands that draw them.
  void RecordUploads(VkCommandBuffer commands);
  // Forgets the pending copies, once the commands that hold them were submitted.
  void CommitUploads();

  // Valid once a bitmap was found.
  VkDescriptorSetLayout set_layout() const { return set_layout_.get(); }

  TextureStats stats() const;

 private:
  // The view goes before its image.
  struct Texture {
    GpuImage image{};
    UniqueImageView view{};
    ImageSet descriptor{};
  };
  struct Entry {
    std::weak_ptr<const Bitmap> bitmap{};
    Texture texture{};
    VkExtent2D extent{};
    GpuBuffer staging{};  // The pixels, until their copy was submitted.
  };

  std::expected<Entry, Error> Create(const std::shared_ptr<const Bitmap>& bitmap);
  // Makes the sampler and the set layout, if they are not there.
  std::expected<void, Error> CreateLayout();

  Device* device_;
  UniqueSampler sampler_;  // Built into the layout, so it goes after it.
  UniqueDescriptorSetLayout set_layout_;
  std::unordered_map<uint64_t, Entry> entries_;  // By the bitmap's id.
  std::vector<uint64_t> pending_;                // The entries whose texture is still empty.
  VkDeviceSize retired_bytes_ = 0;  // Handed to the deletion queue since the last release.
  TextureStats stats_;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_TEXTURE_CACHE_HPP_
