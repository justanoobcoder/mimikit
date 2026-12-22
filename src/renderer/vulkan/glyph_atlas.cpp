#include "renderer/vulkan/glyph_atlas.hpp"

#include <algorithm>
#include <functional>
#include <span>
#include <utility>

#include "renderer/vulkan/check.hpp"
#include "renderer/vulkan/frame_slot.hpp"

namespace mimikit {
namespace {

// Holds a few hundred glyphs of body text in 256 KiB.
constexpr uint32_t kInitialSide = 512;
constexpr uint32_t kLargestSide = 4096;

}  // namespace

std::size_t GlyphAtlas::KeyHash::operator()(const Key& key) const {
  uint64_t hash = key.face;
  for (const uint64_t part :
       {uint64_t{key.glyph}, uint64_t{key.size_64}, static_cast<uint64_t>(key.quarter)}) {
    // The multiplier of Fibonacci hashing spreads small numbers over all bits.
    hash = (hash ^ part) * 0x9E3779B97F4A7C15;
  }
  return std::hash<uint64_t>{}(hash);
}

std::expected<void, Error> GlyphAtlas::CreateRasterizer() {
  if (!rasterizer_) {
    auto rasterizer = GlyphRasterizer::Create();
    if (!rasterizer) {
      return std::unexpected(rasterizer.error());
    }
    rasterizer_ = std::move(*rasterizer);
  }
  return {};
}

std::expected<bool, Error> GlyphAtlas::IsScalable(const std::shared_ptr<const FontFace>& face) {
  if (auto created = CreateRasterizer(); !created) {
    return std::unexpected(created.error());
  }
  return rasterizer_->IsScalable(face).value_or(true);
}

std::expected<GlyphAtlas::Found, Error> GlyphAtlas::Find(
  const std::shared_ptr<const FontFace>& face, uint32_t glyph, uint32_t size_64, int quarter) {
  const Key key{face->id(), glyph, size_64, quarter};
  if (const auto it = glyphs_.find(key); it != glyphs_.end()) {
    if (!it->second || it->second->width == 0) {
      return Found{};
    }
    return Found{State::kDraw, *it->second};
  }
  if (auto created = CreateRasterizer(); !created) {
    return std::unexpected(created.error());
  }
  auto bitmap = rasterizer_->Rasterize(face, glyph, static_cast<float>(size_64) / 64, quarter);
  // A broken font can put a glyph too far from its origin for the entry's fields.
  if (!bitmap || !std::in_range<int16_t>(bitmap->left) || !std::in_range<int16_t>(bitmap->top)) {
    ++stats_.failures;
    glyphs_.emplace(key, std::nullopt);
    return Found{};
  }
  if (bitmap->size.width == 0) {
    glyphs_.emplace(key, AtlasGlyph{});
    return Found{};
  }
  return Place(key, *bitmap);
}

std::expected<GlyphAtlas::Found, Error> GlyphAtlas::Place(const Key& key,
                                                          const GlyphBitmap& bitmap) {
  const std::size_t kind = bitmap.color ? 1 : 0;
  // The smallest largest image that Vulkan 1.3 allows, 4096, holds any glyph.
  const uint32_t limit = std::min(kLargestSide, device_->max_image_size());
  if (!pages_[kind]) {
    auto page = CreatePage(bitmap.color, std::min(kInitialSide, limit));
    if (!page) {
      return std::unexpected(page.error());
    }
    pages_[kind] = std::move(*page);
  }
  Page& page = *pages_[kind];
  const auto position = page.packer.Add(bitmap.size.width, bitmap.size.height);
  if (!position) {
    const uint32_t side = page.packer.side();
    if (side >= limit) {
      if (emptied_[kind]) {
        // This frame alone needs more than the largest image.
        ++stats_.dropped;
        return Found{};
      }
      emptied_[kind] = true;
    }
    if (auto replaced = Replace(bitmap.color, std::min(2 * side, limit)); !replaced) {
      return std::unexpected(replaced.error());
    }
    return Found{.state = State::kReplaced};
  }

  // Offsets of copies must be multiples of the texel size, at most 4 here.
  pending_.resize((pending_.size() + 3) / 4 * 4);
  page.copies.push_back({
    .bufferOffset = pending_.size(),
    .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
    .imageOffset = {static_cast<int32_t>(position->x), static_cast<int32_t>(position->y), 0},
    .imageExtent = {bitmap.size.width, bitmap.size.height, 1},
  });
  const auto bytes = std::as_bytes(std::span(bitmap.pixels));
  pending_.insert(pending_.end(), bytes.begin(), bytes.end());
  // Sides are at most 4096, and `Find` checked the offsets.
  const AtlasGlyph entry{
    .x = static_cast<uint16_t>(position->x),
    .y = static_cast<uint16_t>(position->y),
    .width = static_cast<uint16_t>(bitmap.size.width),
    .height = static_cast<uint16_t>(bitmap.size.height),
    .left = static_cast<int16_t>(bitmap.left),
    .top = static_cast<int16_t>(bitmap.top),
    .color = bitmap.color,
  };
  glyphs_.emplace(key, entry);
  return Found{State::kDraw, entry};
}

std::expected<std::unique_ptr<GlyphAtlas::Page>, Error> GlyphAtlas::CreatePage(bool color,
                                                                               uint32_t side) {
  VkDevice device = device_->handle();
  if (set_layout_.get() == VK_NULL_HANDLE) {
    const VkDescriptorSetLayoutBinding binding{
      .binding = 0,
      .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
      .descriptorCount = 1,
      .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
    };
    const VkDescriptorSetLayoutCreateInfo info{
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 1,
      .pBindings = &binding,
    };
    auto layout = CreateHandle<UniqueDescriptorSetLayout>(vkCreateDescriptorSetLayout, device, info,
                                                          "vkCreateDescriptorSetLayout");
    if (!layout) {
      return std::unexpected(layout.error());
    }
    set_layout_ = std::move(*layout);
  }

  auto page = std::make_unique<Page>(Page{.packer = ShelfPacker(side)});
  const VkFormat format = color ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R8_UNORM;
  auto image = GpuImage::Create(device_->allocator(), format, {side, side},
                                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
  if (!image) {
    return std::unexpected(image.error());
  }
  page->image = std::move(*image);
  // Coverage reads as premultiplied white, so that one shader draws both kinds.
  VkComponentMapping components{};
  if (!color) {
    components = {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R,
                  VK_COMPONENT_SWIZZLE_R};
  }
  auto view = CreateColorView(device, page->image.handle(), format, components);
  if (!view) {
    return std::unexpected(view.error());
  }
  page->view = std::move(*view);

  // A pool of its own, so that the set goes with the image and a set in use is never updated.
  const VkDescriptorPoolSize pool_size{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1};
  const VkDescriptorPoolCreateInfo pool_info{
    .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
    .maxSets = 1,
    .poolSizeCount = 1,
    .pPoolSizes = &pool_size,
  };
  auto pool = CreateHandle<UniqueDescriptorPool>(vkCreateDescriptorPool, device, pool_info,
                                                 "vkCreateDescriptorPool");
  if (!pool) {
    return std::unexpected(pool.error());
  }
  page->pool = std::move(*pool);
  VkDescriptorSetLayout layout = set_layout_.get();
  const VkDescriptorSetAllocateInfo set_info{
    .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
    .descriptorPool = page->pool.get(),
    .descriptorSetCount = 1,
    .pSetLayouts = &layout,
  };
  if (const VkResult result = vkAllocateDescriptorSets(device, &set_info, &page->set);
      result != VK_SUCCESS) {
    return Fail("vkAllocateDescriptorSets", result);
  }
  const VkDescriptorImageInfo image_info{
    .imageView = page->view.get(),
    .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
  };
  const VkWriteDescriptorSet write{
    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
    .dstSet = page->set,
    .descriptorCount = 1,
    .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
    .pImageInfo = &image_info,
  };
  vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
  return page;
}

std::expected<void, Error> GlyphAtlas::Replace(bool color, uint32_t side) {
  auto page = CreatePage(color, side);
  if (!page) {
    return std::unexpected(page.error());
  }
  std::unique_ptr<Page>& current = pages_[color ? 1 : 0];
  device_->deletion_queue().Push(device_->last_submitted(), std::move(current));
  current = std::move(*page);
  ++stats_.replacements;
  std::erase_if(
    glyphs_, [color](const auto& entry) { return !entry.second || entry.second->color == color; });
  return {};
}

std::expected<void, Error> GlyphAtlas::RecordUploads(VkCommandBuffer commands, GpuBuffer& staging) {
  const auto has_copies = [](const std::unique_ptr<Page>& page) {
    return page && !page->copies.empty();
  };
  if (std::ranges::none_of(pages_, has_copies)) {
    return {};
  }
  if (auto written =
        WriteGrowing(staging, device_->allocator(), pending_, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
      !written) {
    return written;
  }
  // Frames in flight may still sample the image. New glyphs only go to texels that no earlier frame
  // reads, but the layout changes for the whole image.
  constexpr ImageUse kSampled{VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                              VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
  constexpr ImageUse kUnused{VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};
  constexpr ImageUse kCopied{VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                             VK_ACCESS_2_TRANSFER_WRITE_BIT};
  for (const std::unique_ptr<Page>& page : pages_) {
    if (!has_copies(page)) {
      continue;
    }
    VkImage image = page->image.handle();
    TransitionImage(commands, image, page->initialized ? kSampled : kUnused, kCopied);
    vkCmdCopyBufferToImage(commands, staging.handle(), image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           static_cast<uint32_t>(page->copies.size()), page->copies.data());
    TransitionImage(commands, image, kCopied, kSampled);
  }
  return {};
}

void GlyphAtlas::CommitUploads() {
  for (const std::unique_ptr<Page>& page : pages_) {
    if (page && !page->copies.empty()) {
      stats_.uploads += page->copies.size();
      page->copies.clear();
      page->initialized = true;
    }
  }
  pending_.clear();
}

AtlasStats GlyphAtlas::stats() const {
  AtlasStats stats = stats_;
  stats.coverage_side = pages_[0] ? pages_[0]->packer.side() : 0;
  stats.color_side = pages_[1] ? pages_[1]->packer.side() : 0;
  return stats;
}

}  // namespace mimikit
