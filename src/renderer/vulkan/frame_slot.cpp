#include "renderer/vulkan/frame_slot.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <vector>

#include "renderer/vulkan/check.hpp"

namespace mimikit {
namespace {

// Room for a small window; the buffer doubles when a frame needs more.
constexpr VkDeviceSize kInitialInstances = 64;

}  // namespace

void TransitionImage(VkCommandBuffer commands, VkImage image, const ImageUse& before,
                     const ImageUse& after) {
  const VkImageMemoryBarrier2 barrier{
    .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
    .srcStageMask = before.stage,
    .srcAccessMask = before.access,
    .dstStageMask = after.stage,
    .dstAccessMask = after.access,
    .oldLayout = before.layout,
    .newLayout = after.layout,
    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    .image = image,
    .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
  };
  const VkDependencyInfo dependency{
    .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .imageMemoryBarrierCount = 1,
    .pImageMemoryBarriers = &barrier,
  };
  vkCmdPipelineBarrier2(commands, &dependency);
}

std::expected<FrameSlot, Error> FrameSlot::Create(Device& device) {
  FrameSlot slot(device);
  const VkCommandPoolCreateInfo pool_info{
    .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
    .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
    .queueFamilyIndex = device.queue_family(),
  };
  auto pool = CreateHandle<UniqueCommandPool>(vkCreateCommandPool, device.handle(), pool_info,
                                              "vkCreateCommandPool");
  if (!pool) {
    return std::unexpected(pool.error());
  }
  slot.pool_ = std::move(*pool);
  const VkCommandBufferAllocateInfo buffer_info{
    .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
    .commandPool = slot.pool_.get(),
    .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
    .commandBufferCount = 1,
  };
  if (const VkResult result =
        vkAllocateCommandBuffers(device.handle(), &buffer_info, &slot.commands_);
      result != VK_SUCCESS) {
    return Fail("vkAllocateCommandBuffers", result);
  }
  return slot;
}

std::expected<void, Error> FrameSlot::Prepare(const Frame& frame) {
  if (auto waited = device_->Wait(submitted_); !waited) {
    return waited;
  }
  const std::vector<RectInstance> instances = BuildInstances(frame);
  instance_count_ = static_cast<uint32_t>(instances.size());
  if (instances.empty()) {
    return {};
  }
  const std::span<const std::byte> bytes = std::as_bytes(std::span(instances));
  if (bytes.size() > instances_.size()) {
    // The wait above means the GPU is done with the old buffer.
    const auto size = std::max<VkDeviceSize>(
      {bytes.size(), 2 * instances_.size(), kInitialInstances * sizeof(RectInstance)});
    auto buffer = GpuBuffer::Create(device_->allocator(), size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                    VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    if (!buffer) {
      return std::unexpected(buffer.error());
    }
    instances_ = std::move(*buffer);
  }
  return instances_.Write(bytes);
}

std::expected<VkCommandBuffer, Error> FrameSlot::Begin() {
  if (const VkResult result = vkResetCommandPool(device_->handle(), pool_.get(), 0);
      result != VK_SUCCESS) {
    return Fail("vkResetCommandPool", result);
  }
  const VkCommandBufferBeginInfo info{
    .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
    .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
  };
  if (const VkResult result = vkBeginCommandBuffer(commands_, &info); result != VK_SUCCESS) {
    return Fail("vkBeginCommandBuffer", result);
  }
  return commands_;
}

void FrameSlot::Render(const RectPipeline& pipeline, VkImageView view, VkExtent2D extent,
                       const Color& background) const {
  const std::array<float, 4> clear = Premultiply(background);
  const VkRenderingAttachmentInfo attachment{
    .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
    .imageView = view,
    .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
    .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
    .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    .clearValue = {.color = {.float32 = {clear[0], clear[1], clear[2], clear[3]}}},
  };
  const VkRenderingInfo info{
    .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
    .renderArea = {.extent = extent},
    .layerCount = 1,
    .colorAttachmentCount = 1,
    .pColorAttachments = &attachment,
  };
  vkCmdBeginRendering(commands_, &info);
  if (instance_count_ != 0) {
    pipeline.Draw(commands_, instances_.handle(), instance_count_, extent);
  }
  vkCmdEndRendering(commands_);
}

std::expected<uint64_t, Error> FrameSlot::Submit(VkSemaphore wait, VkSemaphore signal) {
  if (const VkResult result = vkEndCommandBuffer(commands_); result != VK_SUCCESS) {
    return Fail("vkEndCommandBuffer", result);
  }
  auto value = device_->Submit(commands_, wait, signal);
  if (value) {
    submitted_ = *value;
  }
  return value;
}

}  // namespace mimikit
