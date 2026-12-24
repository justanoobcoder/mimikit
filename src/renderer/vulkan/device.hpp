#ifndef MIMIKIT_RENDERER_VULKAN_DEVICE_HPP_
#define MIMIKIT_RENDERER_VULKAN_DEVICE_HPP_

#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include <vk_mem_alloc.h>
#include <vulkan/vulkan.h>

#include "mimikit/error.hpp"
#include "renderer/vulkan/deletion_queue.hpp"
#include "renderer/vulkan/handle.hpp"
#include "renderer/vulkan/instance.hpp"
#include "renderer/warnings.hpp"

namespace mimikit {

// How long to wait for the GPU before giving up on it.
inline constexpr uint64_t kGpuTimeoutNs = 5'000'000'000;

// Returns the swapchain maintenance extension among those of a device that goes with a surface
// maintenance extension enabled on the instance, both KHR or both EXT, or null. KHR comes first.
const char* SwapchainMaintenanceExtension(std::span<const std::string_view> surface_maintenance,
                                          const std::vector<VkExtensionProperties>& device);

// The logical device with its one queue, its memory allocator and the timeline that counts the
// submitted frames. Belongs to the render thread.
class Device {
 public:
  static std::expected<std::unique_ptr<Device>, Error> Create(const VulkanRendererOptions& options);
  Device(const Device&) = delete;
  Device& operator=(const Device&) = delete;
  // Waits for the GPU to be idle.
  ~Device();

  VkInstance instance() const { return instance_->handle(); }
  VkPhysicalDevice physical_device() const { return physical_device_; }
  VkDevice handle() const { return device_.get(); }
  VkQueue queue() const { return queue_; }
  uint32_t queue_family() const { return queue_family_; }
  VmaAllocator allocator() const { return allocator_.get(); }
  // Whether presents can signal a fence (swapchain_maintenance1).
  bool has_present_fences() const { return has_present_fences_; }
  // The longest side of a 2D image.
  uint32_t max_image_size() const { return max_image_size_; }
  uint64_t last_submitted() const { return last_submitted_; }
  DeletionQueue& deletion_queue() { return deletion_queue_; }
  Warnings& warnings() { return warnings_; }

  // Submits `commands`, optionally waiting for and signaling a binary semaphore, and returns the
  // timeline value that is reached once they have finished.
  std::expected<uint64_t, Error> Submit(VkCommandBuffer commands, VkSemaphore wait,
                                        VkSemaphore signal);

  // Blocks until the timeline reached `value`, at most `kGpuTimeoutNs`.
  std::expected<void, Error> Wait(uint64_t value) const;

  // Destroys the queued objects that the GPU has finished with.
  std::expected<void, Error> CollectGarbage();

 private:
  struct DeviceDeleter {
    void operator()(VkDevice device) const { vkDestroyDevice(device, nullptr); }
  };
  struct AllocatorDeleter {
    void operator()(VmaAllocator allocator) const { vmaDestroyAllocator(allocator); }
  };

  Device() = default;

  std::expected<void, Error> PickPhysicalDevice(const VulkanRendererOptions& options);
  std::expected<void, Error> CreateLogicalDevice();

  // Destroyed bottom up: queued objects first, the instance last.
  std::unique_ptr<Instance> instance_;
  VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
  uint32_t queue_family_ = 0;
  uint32_t max_image_size_ = 0;
  bool has_present_fences_ = false;
  std::unique_ptr<VkDevice_T, DeviceDeleter> device_;
  VkQueue queue_ = VK_NULL_HANDLE;
  std::unique_ptr<VmaAllocator_T, AllocatorDeleter> allocator_;
  UniqueSemaphore timeline_;
  uint64_t last_submitted_ = 0;
  DeletionQueue deletion_queue_;
  Warnings warnings_;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_DEVICE_HPP_
