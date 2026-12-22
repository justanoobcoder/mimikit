#ifndef MIMIKIT_RENDERER_VULKAN_SWAPCHAIN_HPP_
#define MIMIKIT_RENDERER_VULKAN_SWAPCHAIN_HPP_

#include <expected>
#include <memory>
#include <vector>

#include <vulkan/vulkan.h>

#include "mimikit/error.hpp"
#include "renderer/vulkan/device.hpp"
#include "renderer/vulkan/handle.hpp"
#include "scene/frame.hpp"

namespace mimikit {

// One image of a swapchain and what presenting it needs.
struct SwapchainImage {
  VkImage image = VK_NULL_HANDLE;  // Owned by the swapchain.
  UniqueImageView view;
  // Per image, not per frame in flight: only acquiring the image again shows that the present
  // which waited on it is over.
  UniqueSemaphore render_finished;
  UniqueFence present_fence;  // Only with present fences.
  bool present_pending = false;
};

// A swapchain and its images. It destroys at once, so its owner retires it through the deletion
// queue.
class Swapchain {
 public:
  // `old` is the swapchain being replaced, or VK_NULL_HANDLE. Vulkan retires it even on failure.
  static std::expected<std::unique_ptr<Swapchain>, Error> Create(const Device& device,
                                                                 VkSurfaceKHR surface,
                                                                 PixelSize size,
                                                                 VkSwapchainKHR old);

  VkSwapchainKHR handle() const { return swapchain_.get(); }
  VkFormat format() const { return format_; }
  VkExtent2D extent() const { return extent_; }
  // The size that was asked for, which the surface may have limited.
  PixelSize requested_size() const { return requested_size_; }
  SwapchainImage& image(uint32_t index) { return images_[index]; }

  // Waits for the presents that signal a fence.
  std::expected<void, Error> WaitForPresents(VkDevice device) const;

 private:
  std::expected<void, Error> CreateImages(const Device& device);

  VkFormat format_ = VK_FORMAT_UNDEFINED;
  VkExtent2D extent_ = {};
  PixelSize requested_size_;
  // Destroyed after the images' views.
  UniqueSwapchain swapchain_;
  std::vector<SwapchainImage> images_;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_SWAPCHAIN_HPP_
