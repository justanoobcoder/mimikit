#include "renderer/vulkan/swapchain.hpp"

#include <algorithm>

#include "renderer/vulkan/check.hpp"

namespace mimikit {
namespace {

constexpr uint32_t kImageCount = 3;

// UNORM, never SRGB: colors are blended in sRGB space, like in browsers.
std::expected<VkSurfaceFormatKHR, Error> ChooseFormat(VkPhysicalDevice device,
                                                      VkSurfaceKHR surface) {
  auto formats = Enumerate<VkSurfaceFormatKHR>(
    "vkGetPhysicalDeviceSurfaceFormatsKHR",
    [device, surface](uint32_t* count, VkSurfaceFormatKHR* items) {
      return vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, count, items);
    });
  if (!formats) {
    return std::unexpected(formats.error());
  }
  for (const VkSurfaceFormatKHR& format : *formats) {
    if (format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR &&
        (format.format == VK_FORMAT_B8G8R8A8_UNORM || format.format == VK_FORMAT_R8G8B8A8_UNORM)) {
      return format;
    }
  }
  return std::unexpected(Error{"the surface has no 8-bit UNORM format"});
}

std::expected<VkPresentModeKHR, Error> ChoosePresentMode(VkPhysicalDevice device,
                                                         VkSurfaceKHR surface) {
  auto modes = Enumerate<VkPresentModeKHR>(
    "vkGetPhysicalDeviceSurfacePresentModesKHR",
    [device, surface](uint32_t* count, VkPresentModeKHR* items) {
      return vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, count, items);
    });
  if (!modes) {
    return std::unexpected(modes.error());
  }
  // MAILBOX does not block on a hidden window. FIFO is always there.
  return std::ranges::contains(*modes, VK_PRESENT_MODE_MAILBOX_KHR) ? VK_PRESENT_MODE_MAILBOX_KHR
                                                                    : VK_PRESENT_MODE_FIFO_KHR;
}

}  // namespace

std::expected<std::unique_ptr<Swapchain>, Error> Swapchain::Create(const Device& device,
                                                                   VkSurfaceKHR surface,
                                                                   PixelSize size,
                                                                   VkSwapchainKHR old) {
  VkSurfaceCapabilitiesKHR capabilities;
  if (const VkResult result =
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device.physical_device(), surface, &capabilities);
      result != VK_SUCCESS) {
    return Fail("vkGetPhysicalDeviceSurfaceCapabilitiesKHR", result);
  }
  auto format = ChooseFormat(device.physical_device(), surface);
  if (!format) {
    return std::unexpected(format.error());
  }
  auto present_mode = ChoosePresentMode(device.physical_device(), surface);
  if (!present_mode) {
    return std::unexpected(present_mode.error());
  }

  auto self = std::make_unique<Swapchain>();
  self->format_ = format->format;
  self->requested_size_ = size;
  // Wayland has no current extent: the swapchain decides the size of the surface.
  self->extent_ = {
    std::clamp(size.width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width),
    std::clamp(size.height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height),
  };
  uint32_t image_count = std::max(kImageCount, capabilities.minImageCount);
  if (capabilities.maxImageCount != 0) {
    image_count = std::min(image_count, capabilities.maxImageCount);
  }
  const bool premultiplied =
    (capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR) != 0;
  const VkSwapchainCreateInfoKHR info{
    .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
    .surface = surface,
    .minImageCount = image_count,
    .imageFormat = format->format,
    .imageColorSpace = format->colorSpace,
    .imageExtent = self->extent_,
    .imageArrayLayers = 1,
    .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
    .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
    .preTransform = capabilities.currentTransform,
    .compositeAlpha =
      premultiplied ? VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR : VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
    .presentMode = *present_mode,
    .clipped = VK_TRUE,
    .oldSwapchain = old,
  };
  auto swapchain = CreateHandle<UniqueSwapchain>(vkCreateSwapchainKHR, device.handle(), info,
                                                 "vkCreateSwapchainKHR");
  if (!swapchain) {
    return std::unexpected(swapchain.error());
  }
  self->swapchain_ = std::move(*swapchain);
  if (auto images = self->CreateImages(device); !images) {
    return std::unexpected(images.error());
  }
  return self;
}

std::expected<void, Error> Swapchain::CreateImages(const Device& device) {
  auto images =
    Enumerate<VkImage>("vkGetSwapchainImagesKHR", [this, &device](uint32_t* count, VkImage* items) {
      return vkGetSwapchainImagesKHR(device.handle(), handle(), count, items);
    });
  if (!images) {
    return std::unexpected(images.error());
  }
  const VkSemaphoreCreateInfo semaphore_info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  const VkFenceCreateInfo fence_info{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  for (VkImage image : *images) {
    SwapchainImage& entry = images_.emplace_back();
    entry.image = image;
    const VkImageViewCreateInfo view_info{
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = image,
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = format_,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    auto view = CreateHandle<UniqueImageView>(vkCreateImageView, device.handle(), view_info,
                                              "vkCreateImageView");
    if (!view) {
      return std::unexpected(view.error());
    }
    entry.view = std::move(*view);
    auto semaphore = CreateHandle<UniqueSemaphore>(vkCreateSemaphore, device.handle(),
                                                   semaphore_info, "vkCreateSemaphore");
    if (!semaphore) {
      return std::unexpected(semaphore.error());
    }
    entry.render_finished = std::move(*semaphore);
    if (device.has_present_fences()) {
      auto fence =
        CreateHandle<UniqueFence>(vkCreateFence, device.handle(), fence_info, "vkCreateFence");
      if (!fence) {
        return std::unexpected(fence.error());
      }
      entry.present_fence = std::move(*fence);
    }
  }
  return {};
}

std::expected<void, Error> Swapchain::WaitForPresents(VkDevice device) const {
  for (const SwapchainImage& image : images_) {
    if (!image.present_pending) {
      continue;
    }
    VkFence fence = image.present_fence.get();
    if (const VkResult result = vkWaitForFences(device, 1, &fence, VK_TRUE, kGpuTimeoutNs);
        result != VK_SUCCESS) {
      return Fail("vkWaitForFences", result);
    }
  }
  return {};
}

}  // namespace mimikit
