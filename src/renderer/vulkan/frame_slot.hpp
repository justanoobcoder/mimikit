#ifndef MIMIKIT_RENDERER_VULKAN_FRAME_SLOT_HPP_
#define MIMIKIT_RENDERER_VULKAN_FRAME_SLOT_HPP_

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <vector>

#include <vulkan/vulkan.h>

#include "mimikit/error.hpp"
#include "renderer/draw_list.hpp"
#include "renderer/vulkan/device.hpp"
#include "renderer/vulkan/handle.hpp"
#include "renderer/vulkan/memory.hpp"
#include "renderer/vulkan/pipeline.hpp"
#include "renderer/vulkan/texture_cache.hpp"
#include "renderer/vulkan/vulkan_atlas.hpp"
#include "scene/frame.hpp"

namespace mimikit {

// How an image is, or is about to be, used.
struct ImageUse {
  VkImageLayout layout;
  VkPipelineStageFlags2 stage;
  VkAccessFlags2 access;
};

// An image whose contents do not matter, one that was just copied to, one that fragment shaders
// read, and one that is being drawn into.
inline constexpr ImageUse kUndefinedImage{VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_NONE,
                                          VK_ACCESS_2_NONE};
inline constexpr ImageUse kCopiedImage{VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                       VK_PIPELINE_STAGE_2_COPY_BIT,
                                       VK_ACCESS_2_TRANSFER_WRITE_BIT};
inline constexpr ImageUse kSampledImage{VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                        VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
inline constexpr ImageUse kColorAttachmentImage{
  VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
  VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};

// Records the barrier that takes a color image from one use to the next.
void TransitionImage(VkCommandBuffer commands, VkImage image, const ImageUse& before,
                     const ImageUse& after);

// The command buffer, instance data and staging memory of one frame in flight. Its owner must know
// that the GPU is idle before destroying it. Call `Prepare`, `Begin` and `Submit` in this order.
class FrameSlot {
 public:
  // `device`, `atlas` and `textures` must outlive the slot.
  static std::expected<FrameSlot, Error> Create(Device& device, VulkanAtlas& atlas,
                                                TextureCache& textures);

  // Waits until the GPU finished this slot's previous frame, then uploads the instances.
  std::expected<void, Error> Prepare(const Frame& frame);

  // Starts recording.
  std::expected<VkCommandBuffer, Error> Begin();

  // Records the uploads of new glyphs and pictures, then clearing `view`, of `format`, to the
  // background and drawing the frame over it.
  std::expected<void, Error> Render(Pipelines& pipelines, VkFormat format, VkImageView view,
                                    VkExtent2D extent, const Color& background);

  // Whether the frame has groups.
  bool has_layers() const { return list_.layers > 0; }
  // Hands the layers to the deletion queue, as the GPU may still draw with them.
  void RetireLayers();

  // Ends recording and submits; see `Device::Submit`.
  std::expected<uint64_t, Error> Submit(VkSemaphore wait, VkSemaphore signal);

 private:
  FrameSlot(Device& device, VulkanAtlas& atlas, TextureCache& textures)
      : device_(&device), atlas_(&atlas), textures_(&textures) {}

  // What a group is drawn into. The view goes before its image.
  struct Layer {
    GpuImage image{};
    UniqueImageView view{};
    ImageSet descriptor{};
  };

  // Makes the layers that the list needs, or destroys those that are left from a frame that had
  // some. The slots do not share them, so the GPU is done with them.
  std::expected<void, Error> PrepareLayers(VkFormat format, VkExtent2D extent);
  // Records the start of drawing into `view`, which is emptied to `clear` in `area` or else keeps
  // what is in it.
  void BeginRendering(VkImageView view, const VkRect2D& area,
                      const std::optional<std::array<float, 4>>& clear) const;

  Device* device_;
  VulkanAtlas* atlas_;
  TextureCache* textures_;
  UniqueCommandPool pool_;
  VkCommandBuffer commands_ = VK_NULL_HANDLE;  // Freed with its pool.
  DrawList list_;
  GpuBuffer rects_;
  GpuBuffer strokes_;
  GpuBuffer glyphs_;
  GpuBuffer pictures_;
  GpuBuffer staging_;
  std::vector<Layer> layers_;
  VkFormat layer_format_ = VK_FORMAT_UNDEFINED;
  VkExtent2D layer_extent_{};
  uint64_t submitted_ = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_FRAME_SLOT_HPP_
