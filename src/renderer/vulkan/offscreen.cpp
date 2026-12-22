#include "renderer/vulkan/offscreen.hpp"

#include <cstddef>
#include <span>
#include <utility>

#include <vulkan/vulkan.h>

#include "renderer/vulkan/handle.hpp"
#include "renderer/vulkan/memory.hpp"

namespace mimikit {
namespace {

constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_UNORM;

// What one offscreen frame draws into and is read from. The view goes before its image.
struct Surfaces {
  GpuImage image;
  UniqueImageView view;
  GpuBuffer readback;
};

std::expected<Surfaces, Error> CreateSurfaces(const Device& device, VkExtent2D extent) {
  auto image =
    GpuImage::Create(device.allocator(), kFormat, extent,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
  if (!image) {
    return std::unexpected(image.error());
  }
  const VkImageViewCreateInfo view_info{
    .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
    .image = image->handle(),
    .viewType = VK_IMAGE_VIEW_TYPE_2D,
    .format = kFormat,
    .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
  };
  auto view = CreateHandle<UniqueImageView>(vkCreateImageView, device.handle(), view_info,
                                            "vkCreateImageView");
  if (!view) {
    return std::unexpected(view.error());
  }
  auto readback = GpuBuffer::Create(
    device.allocator(), VkDeviceSize{extent.width} * extent.height * 4,
    VK_BUFFER_USAGE_TRANSFER_DST_BIT, VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT);
  if (!readback) {
    return std::unexpected(readback.error());
  }
  return Surfaces{std::move(*image), std::move(*view), std::move(*readback)};
}

// Copies the drawn image to the buffer and makes the copy visible to the host.
void RecordReadback(VkCommandBuffer commands, const Surfaces& surfaces, VkExtent2D extent) {
  TransitionImage(
    commands, surfaces.image.handle(),
    {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT},
    {VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
     VK_ACCESS_2_TRANSFER_READ_BIT});
  const VkBufferImageCopy region{
    .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
    .imageExtent = {extent.width, extent.height, 1},
  };
  vkCmdCopyImageToBuffer(commands, surfaces.image.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         surfaces.readback.handle(), 1, &region);
  const VkMemoryBarrier2 barrier{
    .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
    .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
    .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
    .dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT,
    .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT,
  };
  const VkDependencyInfo dependency{
    .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .memoryBarrierCount = 1,
    .pMemoryBarriers = &barrier,
  };
  vkCmdPipelineBarrier2(commands, &dependency);
}

}  // namespace

std::expected<Image, Error> DrawOffscreen(Device& device, FrameSlot& slot, RectPipelines& pipelines,
                                          const Frame& frame) {
  if (auto checked = device.CheckImageSize(frame.pixel_size); !checked) {
    return std::unexpected(checked.error());
  }
  auto pipeline = pipelines.Get(kFormat);
  if (!pipeline) {
    return std::unexpected(pipeline.error());
  }
  const VkExtent2D extent{frame.pixel_size.width, frame.pixel_size.height};
  auto surfaces = CreateSurfaces(device, extent);
  if (!surfaces) {
    return std::unexpected(surfaces.error());
  }
  if (auto prepared = slot.Prepare(frame); !prepared) {
    return std::unexpected(prepared.error());
  }
  auto commands = slot.Begin();
  if (!commands) {
    return std::unexpected(commands.error());
  }
  TransitionImage(
    *commands, surfaces->image.handle(),
    {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE},
    {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
     VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT});
  slot.Render(**pipeline, surfaces->view.get(), extent, frame.background);
  RecordReadback(*commands, *surfaces, extent);

  auto value = slot.Submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
  if (!value) {
    return std::unexpected(value.error());
  }
  if (auto waited = device.Wait(*value); !waited) {
    // The GPU may still be drawing into them.
    device.deletion_queue().Push(*value, std::move(*surfaces));
    return std::unexpected(waited.error());
  }
  Image image{.size = frame.pixel_size};
  image.rgba.resize(surfaces->readback.size());
  if (auto read = surfaces->readback.Read(std::as_writable_bytes(std::span(image.rgba))); !read) {
    return std::unexpected(read.error());
  }
  return image;
}

}  // namespace mimikit
