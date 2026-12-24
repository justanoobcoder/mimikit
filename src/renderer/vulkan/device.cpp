#include "renderer/vulkan/device.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>
#include <vector>

// Only forward-declares Wayland's types, so no Wayland header is needed.
#include <vulkan/vulkan_wayland.h>

#include "renderer/vulkan/check.hpp"

namespace mimikit {
namespace {

// Lower is better. An integrated GPU is fast enough for a GUI and keeps a discrete one asleep.
int Rank(VkPhysicalDeviceType type) {
  switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
      return 0;
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
      return 1;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
      return 2;
    case VK_PHYSICAL_DEVICE_TYPE_CPU:
      return 4;
    default:
      return 3;
  }
}

std::optional<uint32_t> FindGraphicsFamily(VkPhysicalDevice device) {
  uint32_t count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
  std::vector<VkQueueFamilyProperties> families(count);
  vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());
  for (uint32_t i = 0; i < count; ++i) {
    if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) {
      return i;
    }
  }
  return std::nullopt;
}

std::expected<std::vector<VkExtensionProperties>, Error> DeviceExtensions(VkPhysicalDevice device) {
  return Enumerate<VkExtensionProperties>("vkEnumerateDeviceExtensionProperties",
                                          [device](uint32_t* count, VkExtensionProperties* items) {
                                            return vkEnumerateDeviceExtensionProperties(
                                              device, nullptr, count, items);
                                          });
}

}  // namespace

const char* SwapchainMaintenanceExtension(std::span<const std::string_view> surface_maintenance,
                                          const std::vector<VkExtensionProperties>& device) {
  struct Pair {
    std::string_view surface;
    const char* swapchain;
  };
  for (const Pair& pair : {Pair{VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME,
                                VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME},
                           Pair{VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME,
                                VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME}}) {
    if (std::ranges::contains(surface_maintenance, pair.surface) &&
        HasExtension(device, pair.swapchain)) {
      return pair.swapchain;
    }
  }
  return nullptr;
}

std::expected<std::unique_ptr<Device>, Error> Device::Create(const VulkanRendererOptions& options) {
  std::unique_ptr<Device> self(new Device());
  auto instance = Instance::Create(options);
  if (!instance) {
    return std::unexpected(instance.error());
  }
  self->instance_ = std::move(*instance);
  if (auto picked = self->PickPhysicalDevice(options); !picked) {
    return std::unexpected(picked.error());
  }
  if (auto created = self->CreateLogicalDevice(); !created) {
    return std::unexpected(created.error());
  }

  const VmaAllocatorCreateInfo allocator_info{
    .physicalDevice = self->physical_device_,
    .device = self->handle(),
    // VMA reserves an eighth of this at first. Its default of 256 MiB would take 32 MiB of video
    // memory for a few kilobytes of rectangles.
    .preferredLargeHeapBlockSize = VkDeviceSize{4} * 1024 * 1024,
    .instance = self->instance(),
    .vulkanApiVersion = VK_API_VERSION_1_3,
  };
  VmaAllocator allocator = VK_NULL_HANDLE;
  if (const VkResult result = vmaCreateAllocator(&allocator_info, &allocator);
      result != VK_SUCCESS) {
    return Fail("vmaCreateAllocator", result);
  }
  self->allocator_.reset(allocator);

  const VkSemaphoreTypeCreateInfo timeline_type{
    .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
    .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
  };
  const VkSemaphoreCreateInfo timeline_info{
    .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
    .pNext = &timeline_type,
  };
  auto timeline = CreateHandle<UniqueSemaphore>(vkCreateSemaphore, self->handle(), timeline_info,
                                                "vkCreateSemaphore");
  if (!timeline) {
    return std::unexpected(timeline.error());
  }
  self->timeline_ = std::move(*timeline);
  return self;
}

Device::~Device() {
  if (device_) {
    // A failure means the device is lost, and then everything may be destroyed.
    static_cast<void>(vkDeviceWaitIdle(handle()));
    deletion_queue_.Clear();
  }
}

std::expected<void, Error> Device::PickPhysicalDevice(const VulkanRendererOptions& options) {
  auto devices = Enumerate<VkPhysicalDevice>(
    "vkEnumeratePhysicalDevices", [this](uint32_t* count, VkPhysicalDevice* items) {
      return vkEnumeratePhysicalDevices(instance(), count, items);
    });
  if (!devices) {
    return std::unexpected(devices.error());
  }
  int best_rank = 0;
  for (VkPhysicalDevice device : *devices) {
    VkPhysicalDeviceProperties properties;
    vkGetPhysicalDeviceProperties(device, &properties);
    // Vulkan 1.3 makes dynamicRendering, synchronization2 and timelineSemaphore mandatory.
    if (properties.apiVersion < VK_API_VERSION_1_3) {
      continue;
    }
    if (!options.allow_software && properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) {
      continue;
    }
    const std::optional<uint32_t> family = FindGraphicsFamily(device);
    auto extensions = DeviceExtensions(device);
    if (!family || !extensions || !HasExtension(*extensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
      continue;
    }
    // Some drivers only find out here that the compositor takes none of their buffers.
    if (options.display != nullptr &&
        vkGetPhysicalDeviceWaylandPresentationSupportKHR(
          device, *family, static_cast<wl_display*>(options.display)) != VK_TRUE) {
      continue;
    }
    const int rank = Rank(properties.deviceType);
    if (physical_device_ == VK_NULL_HANDLE || rank < best_rank) {
      physical_device_ = device;
      queue_family_ = *family;
      max_image_size_ = properties.limits.maxImageDimension2D;
      best_rank = rank;
    }
  }
  if (physical_device_ == VK_NULL_HANDLE) {
    return std::unexpected(Error{
      options.allow_software ? "no device supports Vulkan 1.3 and can present to the compositor"
                             : "no GPU supports Vulkan 1.3 and can present to the compositor"});
  }
  return {};
}

std::expected<void, Error> Device::CreateLogicalDevice() {
  auto available = DeviceExtensions(physical_device_);
  if (!available) {
    return std::unexpected(available.error());
  }
  std::vector<const char*> extensions = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};

  const char* maintenance =
    SwapchainMaintenanceExtension(instance_->surface_maintenance(), *available);
  VkPhysicalDeviceSwapchainMaintenance1FeaturesKHR maintenance_features{
    .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_KHR,
  };
  if (maintenance != nullptr) {
    VkPhysicalDeviceFeatures2 supported{
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
      .pNext = &maintenance_features,
    };
    vkGetPhysicalDeviceFeatures2(physical_device_, &supported);
    has_present_fences_ = maintenance_features.swapchainMaintenance1 == VK_TRUE;
    if (has_present_fences_) {
      extensions.push_back(maintenance);
    }
  }

  VkPhysicalDeviceVulkan13Features features13{
    .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
    .pNext = has_present_fences_ ? &maintenance_features : nullptr,
    .synchronization2 = VK_TRUE,
    .dynamicRendering = VK_TRUE,
  };
  const VkPhysicalDeviceVulkan12Features features12{
    .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
    .pNext = &features13,
    .timelineSemaphore = VK_TRUE,
  };
  const float priority = 1;
  const VkDeviceQueueCreateInfo queue_info{
    .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
    .queueFamilyIndex = queue_family_,
    .queueCount = 1,
    .pQueuePriorities = &priority,
  };
  const VkDeviceCreateInfo info{
    .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
    .pNext = &features12,
    .queueCreateInfoCount = 1,
    .pQueueCreateInfos = &queue_info,
    .enabledExtensionCount = static_cast<uint32_t>(extensions.size()),
    .ppEnabledExtensionNames = extensions.data(),
  };
  VkDevice device = VK_NULL_HANDLE;
  if (const VkResult result = vkCreateDevice(physical_device_, &info, nullptr, &device);
      result != VK_SUCCESS) {
    return Fail("vkCreateDevice", result);
  }
  device_.reset(device);
  vkGetDeviceQueue(device, queue_family_, 0, &queue_);
  return {};
}

std::expected<uint64_t, Error> Device::Submit(VkCommandBuffer commands, VkSemaphore wait,
                                              VkSemaphore signal) {
  const uint64_t value = last_submitted_ + 1;
  const VkSemaphoreSubmitInfo wait_info{
    .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
    .semaphore = wait,
    .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
  };
  const std::array<VkSemaphoreSubmitInfo, 2> signals = {{
    {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
      .semaphore = timeline_.get(),
      .value = value,
      .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
    },
    {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
      .semaphore = signal,
      .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
    },
  }};
  const VkCommandBufferSubmitInfo command_info{
    .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
    .commandBuffer = commands,
  };
  const VkSubmitInfo2 info{
    .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
    .waitSemaphoreInfoCount = wait != VK_NULL_HANDLE ? 1U : 0U,
    .pWaitSemaphoreInfos = &wait_info,
    .commandBufferInfoCount = 1,
    .pCommandBufferInfos = &command_info,
    .signalSemaphoreInfoCount = signal != VK_NULL_HANDLE ? 2U : 1U,
    .pSignalSemaphoreInfos = signals.data(),
  };
  if (const VkResult result = vkQueueSubmit2(queue_, 1, &info, VK_NULL_HANDLE);
      result != VK_SUCCESS) {
    return Fail("vkQueueSubmit2", result);
  }
  last_submitted_ = value;
  return value;
}

std::expected<void, Error> Device::Wait(uint64_t value) const {
  VkSemaphore timeline = timeline_.get();
  const VkSemaphoreWaitInfo info{
    .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
    .semaphoreCount = 1,
    .pSemaphores = &timeline,
    .pValues = &value,
  };
  if (const VkResult result = vkWaitSemaphores(handle(), &info, kGpuTimeoutNs);
      result != VK_SUCCESS) {
    return Fail("vkWaitSemaphores", result);
  }
  return {};
}

std::expected<void, Error> Device::CollectGarbage() {
  uint64_t completed = 0;
  if (const VkResult result = vkGetSemaphoreCounterValue(handle(), timeline_.get(), &completed);
      result != VK_SUCCESS) {
    return Fail("vkGetSemaphoreCounterValue", result);
  }
  deletion_queue_.Collect(completed);
  return {};
}

}  // namespace mimikit
