#include "renderer/vulkan/texture_cache.hpp"

#include <cstddef>
#include <span>
#include <utility>

#include "renderer/image_size.hpp"
#include "renderer/vulkan/frame_slot.hpp"

namespace mimikit {
namespace {

// Less than this may stay until the next frame, so that an animated picture of common size does not
// make the render thread wait for each of its frames.
constexpr VkDeviceSize kWorthAWait = VkDeviceSize{4} * 1024 * 1024;

// Of the pixels of a color picture, and so at least those of any other.
VkDeviceSize PixelBytes(VkExtent2D extent) {
  return VkDeviceSize{extent.width} * extent.height * 4;
}

}  // namespace

void TextureCache::Collect() {
  std::erase_if(entries_, [this](auto& item) {
    Entry& entry = item.second;
    if (!entry.bitmap.expired()) {
      return false;
    }
    // Frames in flight may still sample it.
    retired_bytes_ += PixelBytes(entry.extent);
    device_->deletion_queue().Push(device_->last_submitted(), std::move(entry));
    return true;
  });
}

void TextureCache::ReleaseUnused() {
  Collect();
  // A failure means the device is lost or hangs, which the next frame reports.
  if (std::exchange(retired_bytes_, 0) >= kWorthAWait) {
    static_cast<void>(device_->Wait(device_->last_submitted()));
  }
  static_cast<void>(device_->CollectGarbage());
}

bool TextureCache::Find(const std::shared_ptr<const Bitmap>& bitmap) {
  if (entries_.contains(bitmap->id())) {
    return true;
  }
  const auto [width, height] = bitmap->size();
  if (width == 0 || height == 0) {
    return false;
  }
  auto entry = Create(bitmap);
  if (!entry) {
    ++stats_.failures;
    device_->warnings().Add({"a picture is left out: " + entry.error().message});
    return false;
  }
  entries_.emplace(bitmap->id(), std::move(*entry));
  pending_.push_back(bitmap->id());
  return true;
}

std::expected<TextureCache::Entry, Error> TextureCache::Create(
  const std::shared_ptr<const Bitmap>& bitmap) {
  if (auto fits = CheckImageSize(bitmap->size(), device_->max_image_size()); !fits) {
    return std::unexpected(std::move(fits).error());
  }
  if (auto created = CreateLayout(); !created) {
    return std::unexpected(std::move(created).error());
  }
  Entry entry{.bitmap = bitmap, .extent = {bitmap->size().width, bitmap->size().height}};
  const bool mask = bitmap->format() == BitmapFormat::kMask;
  const VkFormat format = mask ? VK_FORMAT_R8_UNORM : VK_FORMAT_R8G8B8A8_UNORM;
  auto image = GpuImage::Create(device_->allocator(), format, entry.extent,
                                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
  if (!image) {
    return std::unexpected(std::move(image).error());
  }
  entry.texture.image = std::move(*image);
  auto view = CreateColorView(device_->handle(), entry.texture.image.handle(), format,
                              mask ? kCoverageComponents : VkComponentMapping{});
  if (!view) {
    return std::unexpected(std::move(view).error());
  }
  entry.texture.view = std::move(*view);
  auto descriptor = CreateImageSet(device_->handle(), VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                   set_layout_.get(), entry.texture.view.get());
  if (!descriptor) {
    return std::unexpected(std::move(descriptor).error());
  }
  entry.texture.descriptor = std::move(*descriptor);
  // A buffer for this upload alone: one that is kept would stay as large as the largest picture.
  auto staging = GpuBuffer::Create(device_->allocator(), bitmap->pixels().size(),
                                   VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                   VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
  if (!staging) {
    return std::unexpected(std::move(staging).error());
  }
  if (auto written = staging->Write(std::as_bytes(bitmap->pixels())); !written) {
    return std::unexpected(std::move(written).error());
  }
  entry.staging = std::move(*staging);
  return entry;
}

std::expected<void, Error> TextureCache::CreateLayout() {
  if (set_layout_.get() != VK_NULL_HANDLE) {
    return {};
  }
  const VkSamplerCreateInfo info{
    .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
    .magFilter = VK_FILTER_LINEAR,
    .minFilter = VK_FILTER_LINEAR,
    .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
    .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
    .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
  };
  auto sampler =
    CreateHandle<UniqueSampler>(vkCreateSampler, device_->handle(), info, "vkCreateSampler");
  if (!sampler) {
    return std::unexpected(std::move(sampler).error());
  }
  auto layout = CreateImageSetLayout(device_->handle(), VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                     sampler->get());
  if (!layout) {
    return std::unexpected(std::move(layout).error());
  }
  sampler_ = std::move(*sampler);
  set_layout_ = std::move(*layout);
  return {};
}

void TextureCache::RecordUploads(VkCommandBuffer commands) {
  for (const uint64_t id : pending_) {
    const auto it = entries_.find(id);
    if (it == entries_.end()) {
      continue;  // Its bitmap went before the frame that needed it was drawn.
    }
    const Entry& entry = it->second;
    VkImage image = entry.texture.image.handle();
    TransitionImage(commands, image, kUndefinedImage, kCopiedImage);
    const VkBufferImageCopy region{
      .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
      .imageExtent = {entry.extent.width, entry.extent.height, 1},
    };
    vkCmdCopyBufferToImage(commands, entry.staging.handle(), image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    TransitionImage(commands, image, kCopiedImage, kSampledImage);
  }
}

void TextureCache::CommitUploads() {
  for (const uint64_t id : pending_) {
    if (const auto it = entries_.find(id); it != entries_.end()) {
      ++stats_.uploads;
      retired_bytes_ += PixelBytes(it->second.extent);
      device_->deletion_queue().Push(device_->last_submitted(), std::move(it->second.staging));
    }
  }
  pending_.clear();
}

TextureStats TextureCache::stats() const {
  TextureStats stats = stats_;
  stats.textures = static_cast<uint32_t>(entries_.size());
  return stats;
}

}  // namespace mimikit
