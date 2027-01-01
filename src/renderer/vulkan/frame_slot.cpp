#include "renderer/vulkan/frame_slot.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <utility>

#include "renderer/vulkan/check.hpp"

namespace mimikit {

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

namespace {

// Records the barrier before drawing into an image goes on, which stays as it is.
void ContinueRendering(VkCommandBuffer commands) {
  const VkMemoryBarrier2 barrier{
    .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
    .srcStageMask = kColorAttachmentImage.stage,
    .srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    .dstStageMask = kColorAttachmentImage.stage,
    .dstAccessMask = kColorAttachmentImage.access,
  };
  const VkDependencyInfo dependency{
    .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
    .memoryBarrierCount = 1,
    .pMemoryBarriers = &barrier,
  };
  vkCmdPipelineBarrier2(commands, &dependency);
}

}  // namespace

std::expected<FrameSlot, Error> FrameSlot::Create(Device& device, VulkanAtlas& atlas,
                                                  TextureCache& textures) {
  FrameSlot slot(device, atlas, textures);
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
  textures_->Collect();
  if (auto built = BuildDrawList(frame, *atlas_, *textures_, list_); !built) {
    return built;
  }
  // The wait above means the GPU is done with the old buffers.
  const std::pair<GpuBuffer&, std::span<const std::byte>> instances[] = {
    {rects_, std::as_bytes(std::span(list_.rects))},
    {strokes_, std::as_bytes(std::span(list_.strokes))},
    {glyphs_, std::as_bytes(std::span(list_.glyphs))},
    {pictures_, std::as_bytes(std::span(list_.pictures))},
  };
  for (const auto& [buffer, bytes] : instances) {
    if (auto written =
          WriteGrowing(buffer, device_->allocator(), bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        !written) {
      return written;
    }
  }
  return {};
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

std::expected<void, Error> FrameSlot::PrepareLayers(VkFormat format, VkExtent2D extent) {
  if (list_.layers == 0 || layer_format_ != format || layer_extent_.width != extent.width ||
      layer_extent_.height != extent.height) {
    layers_.clear();
    layer_format_ = format;
    layer_extent_ = extent;
  }
  if (list_.layers == 0) {
    return {};
  }
  if (auto layout = textures_->CreateLayout(); !layout) {
    return layout;
  }
  while (layers_.size() < list_.layers) {
    auto image = GpuImage::Create(device_->allocator(), format, extent,
                                  VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    if (!image) {
      return std::unexpected(image.error());
    }
    auto view = CreateColorView(device_->handle(), image->handle(), format);
    if (!view) {
      return std::unexpected(view.error());
    }
    auto descriptor = CreateImageSet(device_->handle(), VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                     textures_->set_layout(), view->get());
    if (!descriptor) {
      return std::unexpected(descriptor.error());
    }
    layers_.push_back(
      {.image = std::move(*image), .view = std::move(*view), .descriptor = std::move(*descriptor)});
  }
  return {};
}

void FrameSlot::RetireLayers() {
  if (!layers_.empty()) {
    device_->deletion_queue().Push(submitted_, std::exchange(layers_, {}));
  }
}

void FrameSlot::BeginRendering(VkImageView view, const VkRect2D& area,
                               const std::optional<std::array<float, 4>>& clear) const {
  const std::array<float, 4> color = clear.value_or(std::array<float, 4>{});
  const VkRenderingAttachmentInfo attachment{
    .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
    .imageView = view,
    .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
    .loadOp = clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD,
    .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    .clearValue = {.color = {.float32 = {color[0], color[1], color[2], color[3]}}},
  };
  const VkRenderingInfo info{
    .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
    .renderArea = area,
    .layerCount = 1,
    .colorAttachmentCount = 1,
    .pColorAttachments = &attachment,
  };
  vkCmdBeginRendering(commands_, &info);
}

std::expected<void, Error> FrameSlot::Render(Pipelines& pipelines, VkFormat format,
                                             VkImageView view, VkExtent2D extent,
                                             const Color& background) {
  if (auto prepared = PrepareLayers(format, extent); !prepared) {
    return prepared;
  }
  auto rect = pipelines.Rect(format);
  if (!rect) {
    return std::unexpected(rect.error());
  }
  // Made only for a frame with strokes, text or pictures, so that other apps pay nothing for them.
  const QuadPipeline* stroke = nullptr;
  if (!list_.strokes.empty()) {
    auto created = pipelines.Stroke(format);
    if (!created) {
      return std::unexpected(created.error());
    }
    stroke = *created;
  }
  const QuadPipeline* glyph = nullptr;
  if (!list_.glyphs.empty()) {
    auto created = pipelines.Glyph(format, atlas_->set_layout());
    if (!created) {
      return std::unexpected(created.error());
    }
    glyph = *created;
  }
  const QuadPipeline* picture = nullptr;
  if (!list_.pictures.empty()) {
    auto created = pipelines.Picture(format, textures_->set_layout());
    if (!created) {
      return std::unexpected(created.error());
    }
    picture = *created;
  }
  textures_->RecordUploads(commands_);
  if (auto uploaded = atlas_->RecordUploads(commands_, staging_); !uploaded) {
    return uploaded;
  }
  const VkRect2D whole{.extent = extent};
  BeginRendering(view, whole, Premultiply(background));
  for (const DrawBatch& batch : list_.batches) {
    if (batch.kind == DrawBatchKind::kGroupStart) {
      vkCmdEndRendering(commands_);
      const Layer& layer = layers_[batch.layer];
      // Another group of this frame may have drawn it.
      TransitionImage(
        commands_, layer.image.handle(),
        {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_NONE},
        kColorAttachmentImage);
      const PixelArea& area = batch.clip.scissor;
      BeginRendering(layer.view.get(),
                     {.offset = {static_cast<int32_t>(area.x), static_cast<int32_t>(area.y)},
                      .extent = {area.width, area.height}},
                     std::array<float, 4>{});
    } else if (batch.kind == DrawBatchKind::kGroupEnd) {
      vkCmdEndRendering(commands_);
      const Layer& layer = layers_[batch.layer];
      TransitionImage(commands_, layer.image.handle(), kColorAttachmentImage, kSampledImage);
      ContinueRendering(commands_);
      BeginRendering(batch.layer == 0 ? view : layers_[batch.layer - 1].view.get(), whole,
                     std::nullopt);
      picture->Draw(commands_, pictures_.handle(), batch.first, batch.count, extent, batch.clip,
                    layer.descriptor.set);
    } else if (batch.kind == DrawBatchKind::kRect) {
      (*rect)->Draw(commands_, rects_.handle(), batch.first, batch.count, extent, batch.clip,
                    VK_NULL_HANDLE);
    } else if (batch.kind == DrawBatchKind::kStroke) {
      stroke->Draw(commands_, strokes_.handle(), batch.first, batch.count, extent, batch.clip,
                   VK_NULL_HANDLE);
    } else if (batch.kind == DrawBatchKind::kPicture) {
      picture->Draw(commands_, pictures_.handle(), batch.first, batch.count, extent, batch.clip,
                    textures_->set(batch.picture));
    } else {
      glyph->Draw(commands_, glyphs_.handle(), batch.first, batch.count, extent, batch.clip,
                  atlas_->set(batch.kind == DrawBatchKind::kColorGlyph));
    }
  }
  vkCmdEndRendering(commands_);
  return {};
}

std::expected<uint64_t, Error> FrameSlot::Submit(VkSemaphore wait, VkSemaphore signal) {
  if (const VkResult result = vkEndCommandBuffer(commands_); result != VK_SUCCESS) {
    return Fail("vkEndCommandBuffer", result);
  }
  auto value = device_->Submit(commands_, wait, signal);
  if (value) {
    submitted_ = *value;
    atlas_->CommitUploads();
    textures_->CommitUploads();
  }
  return value;
}

}  // namespace mimikit
