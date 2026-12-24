#ifndef MIMIKIT_RENDERER_VULKAN_SWAPCHAIN_TARGET_HPP_
#define MIMIKIT_RENDERER_VULKAN_SWAPCHAIN_TARGET_HPP_

#include <cstddef>
#include <expected>
#include <functional>
#include <memory>
#include <vector>

#include <vulkan/vulkan.h>

#include "mimikit/error.hpp"
#include "renderer/renderer.hpp"
#include "renderer/vulkan/device.hpp"
#include "renderer/vulkan/frame_slot.hpp"
#include "renderer/vulkan/handle.hpp"
#include "renderer/vulkan/pipeline.hpp"
#include "renderer/vulkan/swapchain.hpp"
#include "renderer/vulkan/texture_cache.hpp"
#include "renderer/vulkan/vulkan_atlas.hpp"
#include "scene/frame.hpp"

namespace mimikit {

// Draws to a Wayland surface through a swapchain.
class SwapchainTarget final : public RenderTarget {
 public:
  // `device`, `atlas`, `textures` and `pipelines` must outlive the target.
  static std::expected<std::unique_ptr<SwapchainTarget>, Error> Create(
    Device& device, VulkanAtlas& atlas, TextureCache& textures, Pipelines& pipelines,
    const NativeSurface& surface);
  // Waits for the GPU, because the native surface may go away right after.
  ~SwapchainTarget() override;

  std::expected<void, Error> Draw(const Frame& frame,
                                  std::move_only_function<void()> before_present) override;

 private:
  struct SurfaceDeleter {
    VkInstance instance;
    void operator()(VkSurfaceKHR surface) const { vkDestroySurfaceKHR(instance, surface, nullptr); }
  };
  // What one frame in flight needs.
  struct InFlight {
    FrameSlot slot;
    UniqueSemaphore image_acquired;
  };
  enum class Outcome { kPresented, kOutOfDate };

  SwapchainTarget(Device& device, VulkanAtlas& atlas, TextureCache& textures, Pipelines& pipelines)
      : device_(device),
        atlas_(atlas),
        textures_(textures),
        pipelines_(pipelines),
        surface_(nullptr, {device.instance()}) {}

  std::expected<void, Error> CreateFrames();
  std::expected<void, Error> Recreate(PixelSize size);
  // Hands the swapchain to the deletion queue once no present uses it.
  void Retire(std::unique_ptr<Swapchain> swapchain);
  std::expected<Outcome, Error> DrawOnce(const Frame& frame,
                                         std::move_only_function<void()>& before_present);
  // Renders into the acquired image and presents it.
  std::expected<Outcome, Error> Present(InFlight& frame_in_flight, uint32_t index,
                                        const Frame& frame,
                                        std::move_only_function<void()>& before_present);

  Device& device_;
  VulkanAtlas& atlas_;
  TextureCache& textures_;
  Pipelines& pipelines_;
  // Destroyed after the swapchain and the frames.
  std::unique_ptr<VkSurfaceKHR_T, SurfaceDeleter> surface_;
  std::vector<InFlight> frames_;
  std::size_t next_frame_ = 0;
  std::unique_ptr<Swapchain> swapchain_;
  bool stale_ = false;  // Recreate before the next acquire.
  // A frame failed between acquiring and presenting, which leaves semaphores unusable.
  bool broken_ = false;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_SWAPCHAIN_TARGET_HPP_
