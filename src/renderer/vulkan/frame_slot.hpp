#ifndef MIMIKIT_RENDERER_VULKAN_FRAME_SLOT_HPP_
#define MIMIKIT_RENDERER_VULKAN_FRAME_SLOT_HPP_

#include <cstdint>
#include <expected>

#include <vulkan/vulkan.h>

#include "mimikit/error.hpp"
#include "renderer/vulkan/device.hpp"
#include "renderer/vulkan/handle.hpp"
#include "renderer/vulkan/memory.hpp"
#include "renderer/vulkan/rect_pipeline.hpp"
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

// The command buffer and instance data of one frame in flight. Its owner must know that the GPU is
// idle before destroying it. Call `Prepare`, `Begin` and `Submit` in this order.
class FrameSlot {
 public:
  static std::expected<FrameSlot, Error> Create(Device& device);

  // Waits until the GPU finished this slot's previous frame, then uploads the rectangles.
  std::expected<void, Error> Prepare(const Frame& frame);

  // Starts recording.
  std::expected<VkCommandBuffer, Error> Begin();

  // Records clearing `view` to the background and drawing the rectangles over it.
  void Render(const RectPipeline& pipeline, VkImageView view, VkExtent2D extent,
              const Color& background) const;

  // Ends recording and submits; see `Device::Submit`.
  std::expected<uint64_t, Error> Submit(VkSemaphore wait, VkSemaphore signal);

 private:
  explicit FrameSlot(Device& device) : device_(&device) {}

  Device* device_;
  UniqueCommandPool pool_;
  VkCommandBuffer commands_ = VK_NULL_HANDLE;  // Freed with its pool.
  GpuBuffer instances_;
  uint32_t instance_count_ = 0;
  uint64_t submitted_ = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_FRAME_SLOT_HPP_
