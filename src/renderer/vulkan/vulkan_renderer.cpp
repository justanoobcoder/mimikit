#include "renderer/vulkan/vulkan_renderer.hpp"

#include <utility>

#include "renderer/vulkan/device.hpp"
#include "renderer/vulkan/frame_slot.hpp"
#include "renderer/vulkan/offscreen.hpp"
#include "renderer/vulkan/rect_pipeline.hpp"
#include "renderer/vulkan/swapchain_target.hpp"

namespace mimikit {
namespace {

class VulkanRenderer final : public Renderer {
 public:
  VulkanRenderer(std::unique_ptr<Device> device, FrameSlot offscreen)
      : device_(std::move(device)),
        pipelines_(device_->handle()),
        offscreen_(std::move(offscreen)) {}

  // The other members are destroyed before the device would wait itself.
  ~VulkanRenderer() override {
    // A failure means the device is lost, and then everything may be destroyed.
    vkDeviceWaitIdle(device_->handle());
  }

  std::expected<std::unique_ptr<RenderTarget>, Error> CreateTarget(
    const NativeSurface& surface) override {
    return SwapchainTarget::Create(*device_, pipelines_, surface);
  }

  std::expected<Image, Error> DrawToImage(const Frame& frame) override {
    if (auto collected = device_->CollectGarbage(); !collected) {
      return std::unexpected(collected.error());
    }
    return DrawOffscreen(*device_, offscreen_, pipelines_, frame);
  }

 private:
  std::unique_ptr<Device> device_;
  RectPipelines pipelines_;
  FrameSlot offscreen_;
};

}  // namespace

std::expected<std::unique_ptr<Renderer>, Error> CreateVulkanRenderer(
  const VulkanRendererOptions& options) {
  auto device = Device::Create(options);
  if (!device) {
    return std::unexpected(device.error());
  }
  auto offscreen = FrameSlot::Create(**device);
  if (!offscreen) {
    return std::unexpected(offscreen.error());
  }
  return std::make_unique<VulkanRenderer>(std::move(*device), std::move(*offscreen));
}

}  // namespace mimikit
