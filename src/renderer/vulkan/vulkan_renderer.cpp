#include "renderer/vulkan/vulkan_renderer.hpp"

#include <utility>
#include <vector>

#include "renderer/vulkan/device.hpp"
#include "renderer/vulkan/frame_slot.hpp"
#include "renderer/vulkan/glyph_atlas.hpp"
#include "renderer/vulkan/offscreen.hpp"
#include "renderer/vulkan/pipeline.hpp"
#include "renderer/vulkan/swapchain_target.hpp"
#include "renderer/vulkan/texture_cache.hpp"

namespace mimikit {
namespace {

class VulkanRenderer final : public Renderer {
 public:
  VulkanRenderer(std::unique_ptr<Device> device, std::unique_ptr<GlyphAtlas> atlas,
                 std::unique_ptr<TextureCache> textures, FrameSlot offscreen)
      : device_(std::move(device)),
        atlas_(std::move(atlas)),
        textures_(std::move(textures)),
        pipelines_(device_->handle()),
        offscreen_(std::move(offscreen)) {}

  // The other members are destroyed before the device would wait itself.
  ~VulkanRenderer() override {
    // A failure means the device is lost, and then everything may be destroyed.
    vkDeviceWaitIdle(device_->handle());
  }

  std::expected<std::unique_ptr<RenderTarget>, Error> CreateTarget(
    const NativeSurface& surface) override {
    return SwapchainTarget::Create(*device_, *atlas_, *textures_, pipelines_, surface);
  }

  std::expected<Snapshot, Error> DrawToImage(const Frame& frame) override {
    if (auto collected = device_->CollectGarbage(); !collected) {
      return std::unexpected(collected.error());
    }
    return DrawOffscreen(*device_, offscreen_, pipelines_, frame);
  }

  std::vector<Error> TakeWarnings() override { return device_->warnings().Take(); }

  AtlasStats atlas_stats() const { return atlas_->stats(); }
  TextureStats texture_stats() const { return textures_->stats(); }

 private:
  std::unique_ptr<Device> device_;
  std::unique_ptr<GlyphAtlas> atlas_;
  std::unique_ptr<TextureCache> textures_;
  Pipelines pipelines_;
  FrameSlot offscreen_;
};

}  // namespace

std::expected<std::unique_ptr<Renderer>, Error> CreateVulkanRenderer(
  const VulkanRendererOptions& options) {
  auto device = Device::Create(options);
  if (!device) {
    return std::unexpected(device.error());
  }
  auto atlas = std::make_unique<GlyphAtlas>(**device);
  auto textures = std::make_unique<TextureCache>(**device);
  auto offscreen = FrameSlot::Create(**device, *atlas, *textures);
  if (!offscreen) {
    return std::unexpected(offscreen.error());
  }
  return std::make_unique<VulkanRenderer>(std::move(*device), std::move(atlas), std::move(textures),
                                          std::move(*offscreen));
}

AtlasStats GetAtlasStats(const Renderer& renderer) {
  // No RTTI: the caller vouches for the type.
  return static_cast<const VulkanRenderer&>(renderer).atlas_stats();
}

TextureStats GetTextureStats(const Renderer& renderer) {
  return static_cast<const VulkanRenderer&>(renderer).texture_stats();
}

}  // namespace mimikit
