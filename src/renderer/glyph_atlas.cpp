#include "renderer/glyph_atlas.hpp"

#include <algorithm>
#include <functional>
#include <span>
#include <string>
#include <utility>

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
    warnings_->Add(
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
  // Any device has images that hold the largest glyph.
  const uint32_t limit = std::min(kLargestSide, max_image_size_);
  if (!pages_[kind]) {
    const uint32_t side = std::min(kInitialSide, limit);
    if (auto created = ReplaceImage(color, side); !created) {
      return std::unexpected(created.error());
    }
    pages_[kind].emplace(ShelfPacker(side));
  }
  Page& page = *pages_[kind];
  const auto position = page.packer.Add(size.width, size.height);
  if (!position) {
    if (!emptied_[kind] && !stuck_[kind]) {
      const uint32_t side = page.packer.side();
      // A failure is only reported if the image cannot be emptied either.
      if (side < limit && Replace(color, std::min(2 * side, limit))) {
        return Found{.state = State::kReplaced};
      }
      const auto emptied = Replace(color, side);
      if (emptied) {
        emptied_[kind] = true;
        return Found{.state = State::kReplaced};
      }
      stuck_[kind] = true;
      warnings_->Add({"the glyph atlas cannot get a new image: " + emptied.error().message});
    }
    ++stats_.dropped;
    // Only then does this frame alone need more than the largest image that there can be.
    if (emptied_[kind]) {
      warnings_->Add({"a frame needs more glyphs than the atlas holds"});
    }
    return Found{};
  }

  // Offsets of copies must be multiples of the texel size, at most 4 here.
  pending_.resize((pending_.size() + 3) / 4 * 4);
  page.copies.push_back({.offset = pending_.size(),
                         .x = position->x,
                         .y = position->y,
                         .width = size.width,
                         .height = size.height});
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

std::expected<void, Error> GlyphAtlas::Replace(bool color, uint32_t side) {
  if (auto replaced = ReplaceImage(color, side); !replaced) {
    return replaced;
  }
  pages_[color ? 1 : 0].emplace(ShelfPacker(side));
  // The pixels of the copies that went with the old page. Those of the other page are in between.
  if (copies(!color).empty()) {
    pending_.clear();
  }
  ++stats_.replacements;
  std::erase_if(
    glyphs_, [color](const auto& entry) { return !entry.second || entry.second->color == color; });
  if (!color) {
    masks_.clear();
  }
  return {};
}

std::span<const GlyphAtlas::Copy> GlyphAtlas::copies(bool color) const {
  const std::optional<Page>& page = pages_[color ? 1 : 0];
  return page ? std::span<const Copy>(page->copies) : std::span<const Copy>();
}

void GlyphAtlas::ClearCopies() {
  for (std::optional<Page>& page : pages_) {
    if (page) {
      stats_.uploads += page->copies.size();
      page->copies.clear();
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
