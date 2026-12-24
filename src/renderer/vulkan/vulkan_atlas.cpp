#include "renderer/vulkan/vulkan_atlas.hpp"

#include <utility>
#include <vector>

#include "renderer/vulkan/frame_slot.hpp"

namespace mimikit {

std::expected<std::unique_ptr<VulkanAtlas::Image>, Error> VulkanAtlas::CreateImage(bool color,
                                                                                   uint32_t side) {
  VkDevice device = device_->handle();
  if (set_layout_.get() == VK_NULL_HANDLE) {
    auto layout = CreateImageSetLayout(device, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
    if (!layout) {
      return std::unexpected(layout.error());
    }
    set_layout_ = std::move(*layout);
  }

  auto created = std::make_unique<Image>();
  const VkFormat format = color ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8_UNORM;
  auto image = GpuImage::Create(device_->allocator(), format, {side, side},
                                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
  if (!image) {
    return std::unexpected(image.error());
  }
  created->image = std::move(*image);
  auto view = CreateColorView(device, created->image.handle(), format,
                              color ? VkComponentMapping{} : kCoverageComponents);
  if (!view) {
    return std::unexpected(view.error());
  }
  created->view = std::move(*view);
  auto descriptor = CreateImageSet(device, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, set_layout_.get(),
                                   created->view.get());
  if (!descriptor) {
    return std::unexpected(descriptor.error());
  }
  created->descriptor = std::move(*descriptor);
  return created;
}

std::expected<void, Error> VulkanAtlas::ReplaceImage(bool color, uint32_t side) {
  auto image = CreateImage(color, side);
  if (!image) {
    return std::unexpected(image.error());
  }
  std::unique_ptr<Image>& current = images_[color ? 1 : 0];
  if (current) {
    device_->deletion_queue().Push(device_->last_submitted(), std::move(current));
  }
  current = std::move(*image);
  return {};
}

std::expected<void, Error> VulkanAtlas::RecordUploads(VkCommandBuffer commands,
                                                      GpuBuffer& staging) {
  if (copies(false).empty() && copies(true).empty()) {
    return {};
  }
  if (auto written =
        WriteGrowing(staging, device_->allocator(), pending(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
      !written) {
    return written;
  }
  // Frames in flight may still sample the image. New glyphs only go to texels that no earlier frame
  // reads, but the layout changes for the whole image.
  for (const bool color : {false, true}) {
    if (copies(color).empty()) {
      continue;
    }
    std::vector<VkBufferImageCopy> regions;
    regions.reserve(copies(color).size());
    for (const Copy& copy : copies(color)) {
      regions.push_back({
        .bufferOffset = copy.offset,
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageOffset = {static_cast<int32_t>(copy.x), static_cast<int32_t>(copy.y), 0},
        .imageExtent = {copy.width, copy.height, 1},
      });
    }
    const Image& target = *images_[color ? 1 : 0];
    VkImage image = target.image.handle();
    TransitionImage(commands, image, target.initialized ? kSampledImage : kUndefinedImage,
                    kCopiedImage);
    vkCmdCopyBufferToImage(commands, staging.handle(), image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           static_cast<uint32_t>(regions.size()), regions.data());
    TransitionImage(commands, image, kCopiedImage, kSampledImage);
  }
  return {};
}

void VulkanAtlas::CommitUploads() {
  for (const bool color : {false, true}) {
    if (!copies(color).empty()) {
      images_[color ? 1 : 0]->initialized = true;
    }
  }
  ClearCopies();
}

}  // namespace mimikit
