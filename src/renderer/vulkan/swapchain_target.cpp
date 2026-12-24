#include "renderer/vulkan/swapchain_target.hpp"

#include <utility>

// Only forward-declares Wayland's types, so no Wayland header is needed.
#include <vulkan/vulkan_wayland.h>

#include "renderer/image_size.hpp"
#include "renderer/vulkan/check.hpp"

namespace mimikit {
namespace {

constexpr std::size_t kFramesInFlight = 2;
// A swapchain can go out of date again while it is being replaced, but not forever.
constexpr int kAttempts = 3;
constexpr uint64_t kAcquireTimeoutNs = 1'000'000'000;

}  // namespace

std::expected<std::unique_ptr<SwapchainTarget>, Error> SwapchainTarget::Create(
  Device& device, VulkanAtlas& atlas, TextureCache& textures, Pipelines& pipelines,
  const NativeSurface& surface) {
  if (surface.display == nullptr || surface.surface == nullptr) {
    return std::unexpected(Error{"the native surface is null"});
  }
  std::unique_ptr<SwapchainTarget> self(new SwapchainTarget(device, atlas, textures, pipelines));
  const VkWaylandSurfaceCreateInfoKHR info{
    .sType = VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR,
    .display = static_cast<wl_display*>(surface.display),
    .surface = static_cast<wl_surface*>(surface.surface),
  };
  VkSurfaceKHR handle = VK_NULL_HANDLE;
  if (const VkResult result = vkCreateWaylandSurfaceKHR(device.instance(), &info, nullptr, &handle);
      result != VK_SUCCESS) {
    return Fail("vkCreateWaylandSurfaceKHR", result);
  }
  self->surface_.reset(handle);
  VkBool32 supported = VK_FALSE;
  if (const VkResult result = vkGetPhysicalDeviceSurfaceSupportKHR(
        device.physical_device(), device.queue_family(), handle, &supported);
      result != VK_SUCCESS) {
    return Fail("vkGetPhysicalDeviceSurfaceSupportKHR", result);
  }
  if (supported != VK_TRUE) {
    return std::unexpected(Error{"the GPU cannot present to this surface"});
  }
  if (auto frames = self->CreateFrames(); !frames) {
    return std::unexpected(frames.error());
  }
  return self;
}

SwapchainTarget::~SwapchainTarget() {
  Retire(std::move(swapchain_));
  // A failure means the device is lost, and then everything may be destroyed.
  vkQueueWaitIdle(device_.queue());
  // Retired swapchains must be gone before their surface.
  device_.deletion_queue().Clear();
}

std::expected<void, Error> SwapchainTarget::CreateFrames() {
  const VkSemaphoreCreateInfo info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  for (std::size_t i = 0; i < kFramesInFlight; ++i) {
    auto slot = FrameSlot::Create(device_, atlas_, textures_);
    if (!slot) {
      return std::unexpected(slot.error());
    }
    auto semaphore =
      CreateHandle<UniqueSemaphore>(vkCreateSemaphore, device_.handle(), info, "vkCreateSemaphore");
    if (!semaphore) {
      return std::unexpected(semaphore.error());
    }
    frames_.push_back({std::move(*slot), std::move(*semaphore)});
  }
  return {};
}

std::expected<void, Error> SwapchainTarget::Draw(const Frame& frame,
                                                 std::move_only_function<void()> before_present) {
  if (broken_) {
    return std::unexpected(Error{"the render target failed earlier"});
  }
  if (auto checked = CheckImageSize(frame.pixel_size, device_.max_image_size()); !checked) {
    return checked;
  }
  if (auto collected = device_.CollectGarbage(); !collected) {
    return collected;
  }
  for (int attempt = 0; attempt < kAttempts; ++attempt) {
    auto outcome = DrawOnce(frame, before_present);
    if (!outcome) {
      return std::unexpected(outcome.error());
    }
    if (*outcome == Outcome::kPresented) {
      // Frees a swapchain that this frame replaced, since the next frame may be hours away.
      // The frame was shown, so a failure here is left for the next frame to report.
      static_cast<void>(device_.CollectGarbage());
      return {};
    }
    stale_ = true;
  }
  return std::unexpected(Error{"the swapchain stays out of date"});
}

std::expected<SwapchainTarget::Outcome, Error> SwapchainTarget::DrawOnce(
  const Frame& frame, std::move_only_function<void()>& before_present) {
  if (stale_ || !swapchain_ || swapchain_->requested_size() != frame.pixel_size) {
    if (auto recreated = Recreate(frame.pixel_size); !recreated) {
      return std::unexpected(recreated.error());
    }
  }
  InFlight& in_flight = frames_[next_frame_];
  if (auto prepared = in_flight.slot.Prepare(frame); !prepared) {
    return std::unexpected(prepared.error());
  }
  uint32_t index = 0;
  const VkResult result =
    vkAcquireNextImageKHR(device_.handle(), swapchain_->handle(), kAcquireTimeoutNs,
                          in_flight.image_acquired.get(), VK_NULL_HANDLE, &index);
  if (result == VK_ERROR_OUT_OF_DATE_KHR) {
    return Outcome::kOutOfDate;
  }
  if (result == VK_SUBOPTIMAL_KHR) {
    stale_ = true;
  } else if (result != VK_SUCCESS) {
    return Fail("vkAcquireNextImageKHR", result);
  }
  auto outcome = Present(in_flight, index, frame, before_present);
  if (!outcome) {
    broken_ = true;
  }
  return outcome;
}

std::expected<SwapchainTarget::Outcome, Error> SwapchainTarget::Present(
  InFlight& frame_in_flight, uint32_t index, const Frame& frame,
  std::move_only_function<void()>& before_present) {
  SwapchainImage& image = swapchain_->image(index);
  VkFence fence = image.present_fence.get();
  if (image.present_pending) {
    if (const VkResult result =
          vkWaitForFences(device_.handle(), 1, &fence, VK_TRUE, kGpuTimeoutNs);
        result != VK_SUCCESS) {
      return Fail("vkWaitForFences", result);
    }
    if (const VkResult result = vkResetFences(device_.handle(), 1, &fence); result != VK_SUCCESS) {
      return Fail("vkResetFences", result);
    }
    image.present_pending = false;
  }

  auto commands = frame_in_flight.slot.Begin();
  if (!commands) {
    return std::unexpected(commands.error());
  }
  // The stage matches the wait for the acquire semaphore, so the transition happens after it.
  TransitionImage(
    *commands, image.image,
    {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE},
    {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
     VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT});
  if (auto rendered = frame_in_flight.slot.Render(
        pipelines_, swapchain_->format(), image.view.get(), swapchain_->extent(), frame.background);
      !rendered) {
    return std::unexpected(rendered.error());
  }
  TransitionImage(
    *commands, image.image,
    {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT},
    {VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE});
  VkSemaphore render_finished = image.render_finished.get();
  if (auto submitted =
        frame_in_flight.slot.Submit(frame_in_flight.image_acquired.get(), render_finished);
      !submitted) {
    return std::unexpected(submitted.error());
  }
  next_frame_ = (next_frame_ + 1) % frames_.size();

  const VkSwapchainPresentFenceInfoKHR fence_info{
    .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_KHR,
    .swapchainCount = 1,
    .pFences = &fence,
  };
  VkSwapchainKHR swapchain = swapchain_->handle();
  const VkPresentInfoKHR info{
    .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
    .pNext = device_.has_present_fences() ? &fence_info : nullptr,
    .waitSemaphoreCount = 1,
    .pWaitSemaphores = &render_finished,
    .swapchainCount = 1,
    .pSwapchains = &swapchain,
    .pImageIndices = &index,
  };
  // Once, also when the present is retried.
  if (before_present) {
    before_present();
    before_present = nullptr;
  }
  const VkResult result = vkQueuePresentKHR(device_.queue(), &info);
  // These results still queue the present, which then signals the fence.
  image.present_pending =
    device_.has_present_fences() &&
    (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR || result == VK_ERROR_OUT_OF_DATE_KHR ||
     result == VK_ERROR_SURFACE_LOST_KHR);
  if (result == VK_ERROR_OUT_OF_DATE_KHR) {
    return Outcome::kOutOfDate;
  }
  if (result == VK_SUBOPTIMAL_KHR) {
    stale_ = true;
  } else if (result != VK_SUCCESS) {
    return Fail("vkQueuePresentKHR", result);
  }
  return Outcome::kPresented;
}

std::expected<void, Error> SwapchainTarget::Recreate(PixelSize size) {
  std::unique_ptr<Swapchain> old = std::move(swapchain_);
  auto swapchain =
    Swapchain::Create(device_, surface_.get(), size, old ? old->handle() : VK_NULL_HANDLE);
  Retire(std::move(old));
  if (!swapchain) {
    return std::unexpected(swapchain.error());
  }
  swapchain_ = std::move(*swapchain);
  stale_ = false;
  return {};
}

void SwapchainTarget::Retire(std::unique_ptr<Swapchain> swapchain) {
  if (!swapchain) {
    return;
  }
  // The timeline does not cover presentation, so it needs a wait of its own: for the present
  // fences, or without them for the whole queue.
  if (!device_.has_present_fences() || !swapchain->WaitForPresents(device_.handle())) {
    // After a present that did not finish within the timeout this is the best that is left: it does
    // not cover the presentation itself, but waiting longer could hang for good.
    vkQueueWaitIdle(device_.queue());
  }
  device_.deletion_queue().Push(device_.last_submitted(), std::move(swapchain));
}

}  // namespace mimikit
