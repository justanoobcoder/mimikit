#ifndef MIMIKIT_RENDERER_VULKAN_HANDLE_HPP_
#define MIMIKIT_RENDERER_VULKAN_HANDLE_HPP_

#include <expected>
#include <string_view>
#include <utility>

#include <vulkan/vulkan.h>

#include "mimikit/error.hpp"
#include "renderer/vulkan/check.hpp"

namespace mimikit {

// Owns an object that `Destroy(device, handle, allocator)` destroys. The owner makes sure that the
// GPU no longer uses it, or hands it to the `DeletionQueue`.
template <typename Handle, auto Destroy>
class UniqueHandle {
 public:
  UniqueHandle() = default;
  UniqueHandle(VkDevice device, Handle handle) : device_(device), handle_(handle) {}
  UniqueHandle(const UniqueHandle&) = delete;
  UniqueHandle& operator=(const UniqueHandle&) = delete;
  UniqueHandle(UniqueHandle&& other) noexcept
      : device_(other.device_), handle_(std::exchange(other.handle_, VK_NULL_HANDLE)) {}
  UniqueHandle& operator=(UniqueHandle&& other) noexcept {
    std::swap(device_, other.device_);
    std::swap(handle_, other.handle_);
    return *this;
  }
  ~UniqueHandle() {
    if (handle_ != VK_NULL_HANDLE) {
      Destroy(device_, handle_, nullptr);
    }
  }

  Handle get() const { return handle_; }

 private:
  VkDevice device_ = VK_NULL_HANDLE;
  Handle handle_ = VK_NULL_HANDLE;
};

using UniqueCommandPool = UniqueHandle<VkCommandPool, &vkDestroyCommandPool>;
using UniqueDescriptorPool = UniqueHandle<VkDescriptorPool, &vkDestroyDescriptorPool>;
using UniqueDescriptorSetLayout =
  UniqueHandle<VkDescriptorSetLayout, &vkDestroyDescriptorSetLayout>;
using UniqueFence = UniqueHandle<VkFence, &vkDestroyFence>;
using UniqueImageView = UniqueHandle<VkImageView, &vkDestroyImageView>;
using UniquePipeline = UniqueHandle<VkPipeline, &vkDestroyPipeline>;
using UniquePipelineLayout = UniqueHandle<VkPipelineLayout, &vkDestroyPipelineLayout>;
using UniqueSemaphore = UniqueHandle<VkSemaphore, &vkDestroySemaphore>;
using UniqueShaderModule = UniqueHandle<VkShaderModule, &vkDestroyShaderModule>;
using UniqueSwapchain = UniqueHandle<VkSwapchainKHR, &vkDestroySwapchainKHR>;

// Calls `create(device, &info, nullptr, &handle)` and owns the result. `call` names it in errors.
template <typename Unique, typename Info, typename Handle>
std::expected<Unique, Error> CreateHandle(VkResult (*create)(VkDevice, const Info*,
                                                             const VkAllocationCallbacks*, Handle*),
                                          VkDevice device, const Info& info,
                                          std::string_view call) {
  Handle handle = VK_NULL_HANDLE;
  if (const VkResult result = create(device, &info, nullptr, &handle); result != VK_SUCCESS) {
    return Fail(call, result);
  }
  return Unique(device, handle);
}

// Creates a view of the whole of a plain 2D color image.
inline std::expected<UniqueImageView, Error> CreateColorView(VkDevice device, VkImage image,
                                                             VkFormat format,
                                                             VkComponentMapping components = {}) {
  const VkImageViewCreateInfo info{
    .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
    .image = image,
    .viewType = VK_IMAGE_VIEW_TYPE_2D,
    .format = format,
    .components = components,
    .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
  };
  return CreateHandle<UniqueImageView>(vkCreateImageView, device, info, "vkCreateImageView");
}

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_HANDLE_HPP_
