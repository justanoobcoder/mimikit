#include "renderer/vulkan/glyph_atlas.hpp"

#include <algorithm>
#include <functional>
#include <span>
#include <string>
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
    device_->warnings().Add(
      bitmap ? Error{"font '" + face->options().name + "': a glyph is too far from its origin"}
             : std::move(bitmap).error());
    glyphs_.emplace(key, std::nullopt);
    return Found{};
  }
  if (bitmap->size.width == 0) {
    glyphs_.emplace(key, AtlasGlyph{});
    return Found{};
  }
  auto placed = Place(bitmap->color, bitmap->size, bitmap->pixels);
  if (placed && placed->state == State::kDraw) {
    placed->glyph.left = static_cast<int16_t>(bitmap->left);
    placed->glyph.top = static_cast<int16_t>(bitmap->top);
    glyphs_.emplace(key, placed->glyph);
  }
  return placed;
}

std::expected<GlyphAtlas::Found, Error> GlyphAtlas::FindMask(const Bitmap& mask) {
  if (const auto it = masks_.find(mask.id()); it != masks_.end()) {
    return Found{State::kDraw, it->second};
  }
  if (mask.size().width == 0 || mask.size().height == 0) {
    return Found{};
  }
  auto placed = Place(false, mask.size(), mask.pixels());
  if (placed && placed->state == State::kDraw) {
    masks_.emplace(mask.id(), placed->glyph);
  }
  return placed;
}

std::expected<GlyphAtlas::Found, Error> GlyphAtlas::Place(bool color, PixelSize size,
                                                          std::span<const uint8_t> pixels) {
  const std::size_t kind = color ? 1 : 0;
  // The smallest largest image that Vulkan 1.3 allows, 4096, holds any glyph.
  const uint32_t limit = std::min(kLargestSide, device_->max_image_size());
  if (!pages_[kind]) {
    auto page = CreatePage(color, std::min(kInitialSide, limit));
    if (!page) {
      return std::unexpected(page.error());
    }
    pages_[kind] = std::move(*page);
  }
  Page& page = *pages_[kind];
  const auto position = page.packer.Add(size.width, size.height);
  if (!position) {
    const uint32_t side = page.packer.side();
    if (side >= limit) {
      if (emptied_[kind]) {
        // This frame alone needs more than the largest image.
        ++stats_.dropped;
        device_->warnings().Add({"a frame needs more glyphs than the atlas holds"});
        return Found{};
      }
      emptied_[kind] = true;
    }
    if (auto replaced = Replace(color, std::min(2 * side, limit)); !replaced) {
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
    .imageExtent = {size.width, size.height, 1},
  });
  const auto bytes = std::as_bytes(pixels);
  pending_.insert(pending_.end(), bytes.begin(), bytes.end());
  // Sides are at most 4096.
  const AtlasGlyph entry{
    .x = static_cast<uint16_t>(position->x),
    .y = static_cast<uint16_t>(position->y),
    .width = static_cast<uint16_t>(size.width),
    .height = static_cast<uint16_t>(size.height),
    .color = color,
  };
  return Found{State::kDraw, entry};
}

std::expected<std::unique_ptr<GlyphAtlas::Page>, Error> GlyphAtlas::CreatePage(bool color,
                                                                               uint32_t side) {
  VkDevice device = device_->handle();
  if (set_layout_.get() == VK_NULL_HANDLE) {
    auto layout = CreateImageSetLayout(device, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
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
  auto view = CreateColorView(device, page->image.handle(), format,
                              color ? VkComponentMapping{} : kCoverageComponents);
  if (!view) {
    return std::unexpected(view.error());
  }
  page->view = std::move(*view);
  auto descriptor =
    CreateImageSet(device, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, set_layout_.get(), page->view.get());
  if (!descriptor) {
    return std::unexpected(descriptor.error());
  }
  page->descriptor = std::move(*descriptor);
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
  if (!color) {
    masks_.clear();
  }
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
  for (const std::unique_ptr<Page>& page : pages_) {
    if (!has_copies(page)) {
      continue;
    }
    VkImage image = page->image.handle();
    TransitionImage(commands, image, page->initialized ? kSampledImage : kUndefinedImage,
                    kCopiedImage);
    vkCmdCopyBufferToImage(commands, staging.handle(), image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           static_cast<uint32_t>(page->copies.size()), page->copies.data());
    TransitionImage(commands, image, kCopiedImage, kSampledImage);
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
