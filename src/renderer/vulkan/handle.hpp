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
using UniqueSampler = UniqueHandle<VkSampler, &vkDestroySampler>;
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

// Reads an 8-bit coverage image as premultiplied white, so that a tint gives it its color.
inline constexpr VkComponentMapping kCoverageComponents = {
  VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R};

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

// Creates the layout of a set with one image that fragment shaders read. `sampler` is built into
// the layout, for `VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER`; it must outlive the layout.
inline std::expected<UniqueDescriptorSetLayout, Error> CreateImageSetLayout(
  VkDevice device, VkDescriptorType type, VkSampler sampler = VK_NULL_HANDLE) {
  const VkDescriptorSetLayoutBinding binding{
    .binding = 0,
    .descriptorType = type,
    .descriptorCount = 1,
    .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
    .pImmutableSamplers = sampler != VK_NULL_HANDLE ? &sampler : nullptr,
  };
  const VkDescriptorSetLayoutCreateInfo info{
    .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
    .bindingCount = 1,
    .pBindings = &binding,
  };
  return CreateHandle<UniqueDescriptorSetLayout>(vkCreateDescriptorSetLayout, device, info,
                                                 "vkCreateDescriptorSetLayout");
}

// The set of one image, with a pool of its own, so that the set goes with the image and a set in
// use is never updated.
struct ImageSet {
  UniqueDescriptorPool pool{};
  VkDescriptorSet set = VK_NULL_HANDLE;  // Freed with its pool.
};

// Creates a set of `layout`, made for `type`, that reads `view`.
inline std::expected<ImageSet, Error> CreateImageSet(VkDevice device, VkDescriptorType type,
                                                     VkDescriptorSetLayout layout,
                                                     VkImageView view) {
  const VkDescriptorPoolSize pool_size{type, 1};
  const VkDescriptorPoolCreateInfo pool_info{
    .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
    .maxSets = 1,
    .poolSizeCount = 1,
    .pPoolSizes = &pool_size,
  };
  auto pool = CreateHandle<UniqueDescriptorPool>(vkCreateDescriptorPool, device, pool_info,
                                                 "vkCreateDescriptorPool");
  if (!pool) {
    return std::unexpected(pool.error());
  }
  ImageSet result{.pool = std::move(*pool)};
  const VkDescriptorSetAllocateInfo set_info{
    .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
    .descriptorPool = result.pool.get(),
    .descriptorSetCount = 1,
    .pSetLayouts = &layout,
  };
  if (const VkResult allocated = vkAllocateDescriptorSets(device, &set_info, &result.set);
      allocated != VK_SUCCESS) {
    return Fail("vkAllocateDescriptorSets", allocated);
  }
  const VkDescriptorImageInfo image_info{
    .imageView = view,
    .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
  };
  const VkWriteDescriptorSet write{
    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
    .dstSet = result.set,
    .descriptorCount = 1,
    .descriptorType = type,
    .pImageInfo = &image_info,
  };
  vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
  return result;
}

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_HANDLE_HPP_
