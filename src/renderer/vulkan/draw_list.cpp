#include "renderer/vulkan/draw_list.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <variant>

#include "renderer/vulkan/glyph_atlas.hpp"
#include "text/glyph_rasterizer.hpp"

namespace mimikit {
namespace {

// Extends the last batch by the instance that was just added, or starts a new one.
void AddToBatch(DrawList& list, BatchKind kind, std::size_t instances) {
  if (!list.batches.empty() && list.batches.back().kind == kind) {
    ++list.batches.back().count;
  } else {
    list.batches.push_back(
      {.kind = kind, .first = static_cast<uint32_t>(instances - 1), .count = 1});
  }
}

void AddRect(const Frame& frame, const RoundedRect& source, DrawList& list) {
  const float x = source.rect.x * frame.scale;
  const float y = source.rect.y * frame.scale;
  const float w = source.rect.width * frame.scale;
  const float h = source.rect.height * frame.scale;
  if (w <= 0 || h <= 0 || x >= static_cast<float>(frame.pixel_size.width) ||
      y >= static_cast<float>(frame.pixel_size.height) || x + w <= 0 || y + h <= 0) {
    return;
  }
  const float radius = std::clamp(source.radius * frame.scale, 0.0F, std::min(w, h) / 2);
  list.rects.push_back({
    .rect = {x, y, w, h},
    .fill = Premultiply(source.fill),
    .border_color = Premultiply(source.border_color),
    .shape = {radius, std::max(source.border_width * frame.scale, 0.0F)},
  });
  AddToBatch(list, BatchKind::kRect, list.rects.size());
}

// Returns false if the atlas replaced an image, so that the list must be built again.
std::expected<bool, Error> AddRun(const Frame& frame, const GlyphRun& run, GlyphAtlas& atlas,
                                  DrawList& list) {
  const float size = run.size * frame.scale;
  // Also false for NaN. Larger sizes have no glyph that could be drawn.
  const bool drawable = size > 0 && size <= 4.0F * kMaxGlyphSide && run.color.alpha > 0;
  if (!run.font || !drawable) {
    return true;
  }
  // In 1/64 of a pixel, as FreeType takes it.
  const auto size_64 = static_cast<uint32_t>(std::lround(size * 64));
  const std::array<float, 4> color = Premultiply(run.color);
  // Generous, because the glyph's extent is only known once it is rasterized.
  const float margin = 3 * size;
  const float right = static_cast<float>(frame.pixel_size.width) + margin;
  const float bottom = static_cast<float>(frame.pixel_size.height) + margin;
  std::optional<bool> scalable;  // Asked only for a run with a visible glyph.
  for (const Glyph& glyph : run.glyphs) {
    const float x = (run.origin.x + glyph.position.x) * frame.scale;
    const float y = (run.origin.y + glyph.position.y) * frame.scale;
    // Also false for NaN.
    const bool near_frame = x > -margin && x < right && y > -margin && y < bottom;
    if (!near_frame) {
      continue;
    }
    if (!scalable) {
      auto asked = atlas.IsScalable(run.font);
      if (!asked) {
        return std::unexpected(asked.error());
      }
      scalable = *asked;
    }
    // In quarters of a pixel. Bitmap fonts have no subpixel positions.
    const auto quarters = static_cast<int>(*scalable ? std::lround(x * 4) : std::lround(x) * 4);
    auto found = atlas.Find(run.font, glyph.id, size_64, quarters & 3);
    if (!found) {
      return std::unexpected(found.error());
    }
    if (found->state == GlyphAtlas::State::kReplaced) {
      return false;
    }
    if (found->state == GlyphAtlas::State::kSkip) {
      continue;
    }
    const AtlasGlyph& entry = found->glyph;
    list.glyphs.push_back({
      .position = {static_cast<float>((quarters >> 2) + entry.left),
                   static_cast<float>(static_cast<int>(std::lround(y)) + entry.top)},
      .size = {static_cast<float>(entry.width), static_cast<float>(entry.height)},
      .texel = {static_cast<float>(entry.x), static_cast<float>(entry.y)},
      .tint = entry.color ? std::array{color[3], color[3], color[3], color[3]} : color,
    });
    AddToBatch(list, entry.color ? BatchKind::kColorGlyph : BatchKind::kCoverageGlyph,
               list.glyphs.size());
  }
  return true;
}

}  // namespace

std::array<float, 4> Premultiply(const Color& color) {
  return {color.red * color.alpha, color.green * color.alpha, color.blue * color.alpha,
          color.alpha};
}

std::expected<void, Error> BuildDrawList(const Frame& frame, GlyphAtlas& atlas, DrawList& list) {
  atlas.BeginFrame();
  // Ends, because an image can only grow a few times and is emptied once per frame.
  for (bool complete = false; !complete;) {
    complete = true;
    list.rects.clear();
    list.glyphs.clear();
    list.batches.clear();
    for (const FrameItem& item : frame.items) {
      if (const auto* rect = std::get_if<RoundedRect>(&item)) {
        AddRect(frame, *rect, list);
        continue;
      }
      const auto* run = std::get_if<GlyphRun>(&item);
      if (run == nullptr) {
        continue;  // TODO(milestone 3): apply SetClip.
      }
      auto added = AddRun(frame, *run, atlas, list);
      if (!added) {
        return std::unexpected(added.error());
      }
      if (!*added) {
        complete = false;
        break;
      }
    }
  }
  return {};
}

}  // namespace mimikit
