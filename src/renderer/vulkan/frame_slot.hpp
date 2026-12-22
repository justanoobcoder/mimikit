#ifndef MIMIKIT_RENDERER_VULKAN_FRAME_SLOT_HPP_
#define MIMIKIT_RENDERER_VULKAN_FRAME_SLOT_HPP_

#include <cstdint>
#include <expected>

#include <vulkan/vulkan.h>

#include "mimikit/error.hpp"
#include "renderer/vulkan/device.hpp"
#include "renderer/vulkan/draw_list.hpp"
#include "renderer/vulkan/glyph_atlas.hpp"
#include "renderer/vulkan/handle.hpp"
#include "renderer/vulkan/memory.hpp"
#include "renderer/vulkan/pipeline.hpp"
#include "scene/frame.hpp"

namespace mimikit {

// How an image is, or is about to be, used.
struct ImageUse {
  VkImageLayout layout;
  VkPipelineStageFlags2 stage;
  VkAccessFlags2 access;
};

// Records the barrier that takes a color image from one use to the next.
void TransitionImage(VkCommandBuffer commands, VkImage image, const ImageUse& before,
                     const ImageUse& after);

// The command buffer, instance data and staging memory of one frame in flight. Its owner must know
// that the GPU is idle before destroying it. Call `Prepare`, `Begin` and `Submit` in this order.
class FrameSlot {
 public:
  // `device` and `atlas` must outlive the slot.
  static std::expected<FrameSlot, Error> Create(Device& device, GlyphAtlas& atlas);

  // Waits until the GPU finished this slot's previous frame, then uploads the instances.
  std::expected<void, Error> Prepare(const Frame& frame);

  // Starts recording.
  std::expected<VkCommandBuffer, Error> Begin();

  // Records the new glyphs' upload, then clearing `view`, of `format`, to the background and
  // drawing the frame over it.
  std::expected<void, Error> Render(Pipelines& pipelines, VkFormat format, VkImageView view,
                                    VkExtent2D extent, const Color& background);

  // Ends recording and submits; see `Device::Submit`.
  std::expected<uint64_t, Error> Submit(VkSemaphore wait, VkSemaphore signal);

 private:
  FrameSlot(Device& device, GlyphAtlas& atlas) : device_(&device), atlas_(&atlas) {}

  Device* device_;
  GlyphAtlas* atlas_;
  UniqueCommandPool pool_;
  VkCommandBuffer commands_ = VK_NULL_HANDLE;  // Freed with its pool.
  DrawList list_;
  GpuBuffer rects_;
  GpuBuffer strokes_;
  GpuBuffer glyphs_;
  GpuBuffer staging_;
  uint64_t submitted_ = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_FRAME_SLOT_HPP_
