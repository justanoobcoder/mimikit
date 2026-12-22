#include "renderer/vulkan/frame_slot.hpp"

#include <array>
#include <span>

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

std::expected<FrameSlot, Error> FrameSlot::Create(Device& device, GlyphAtlas& atlas,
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
  if (auto written =
        WriteGrowing(rects_, device_->allocator(), std::as_bytes(std::span(list_.rects)),
                     VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
      !written) {
    return written;
  }
  if (auto written =
        WriteGrowing(strokes_, device_->allocator(), std::as_bytes(std::span(list_.strokes)),
                     VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
      !written) {
    return written;
  }
  if (auto written =
        WriteGrowing(glyphs_, device_->allocator(), std::as_bytes(std::span(list_.glyphs)),
                     VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
      !written) {
    return written;
  }
  return WriteGrowing(pictures_, device_->allocator(), std::as_bytes(std::span(list_.pictures)),
                      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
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

std::expected<void, Error> FrameSlot::Render(Pipelines& pipelines, VkFormat format,
                                             VkImageView view, VkExtent2D extent,
                                             const Color& background) {
  auto rect = pipelines.Rect(format);
  if (!rect) {
    return std::unexpected(rect.error());
  }
  // Made only for a frame with strokes or text, so that other apps pay nothing for them.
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
  for (const DrawBatch& batch : list_.batches) {
    if (batch.kind == DrawBatchKind::kRect) {
      (*rect)->Draw(commands_, rects_.handle(), batch.first, batch.count, extent, batch.scissor,
                    VK_NULL_HANDLE);
    } else if (batch.kind == DrawBatchKind::kStroke) {
      stroke->Draw(commands_, strokes_.handle(), batch.first, batch.count, extent, batch.scissor,
                   VK_NULL_HANDLE);
    } else if (batch.kind == DrawBatchKind::kPicture) {
      picture->Draw(commands_, pictures_.handle(), batch.first, batch.count, extent, batch.scissor,
                    batch.set);
    } else {
      glyph->Draw(commands_, glyphs_.handle(), batch.first, batch.count, extent, batch.scissor,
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
