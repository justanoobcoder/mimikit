#include "renderer/vulkan/draw_list.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <variant>

#include "renderer/vulkan/glyph_atlas.hpp"
#include "renderer/vulkan/texture_cache.hpp"
#include "text/glyph_rasterizer.hpp"

namespace mimikit {
namespace {

// Returns the pixel edge nearest to `edge` that is from 0 to `limit`; 0 for NaN.
uint32_t NearestEdge(float edge, uint32_t limit) {
  if (!(edge > 0)) {
    return 0;
  }
  return edge < static_cast<float>(limit) ? static_cast<uint32_t>(std::lround(edge)) : limit;
}

// Returns the pixels of the frame that `clip` lets through. Each edge is rounded on its own, so
// that clips which share an edge neither overlap nor leave a gap.
VkRect2D Scissor(const Frame& frame, const SetClip& clip) {
  const auto [width, height] = frame.pixel_size;
  if (!clip.rect) {
    return {.extent = {width, height}};
  }
  const Rect& rect = *clip.rect;
  const uint32_t left = NearestEdge(rect.x * frame.scale, width);
  const uint32_t top = NearestEdge(rect.y * frame.scale, height);
  const uint32_t right = NearestEdge((rect.x + rect.width) * frame.scale, width);
  const uint32_t bottom = NearestEdge((rect.y + rect.height) * frame.scale, height);
  return {
    .offset = {static_cast<int32_t>(left), static_cast<int32_t>(top)},
    .extent = {std::max(left, right) - left, std::max(top, bottom) - top},
  };
}

// Returns whether the area covers some of the scissor. False for NaN.
bool Overlaps(const VkRect2D& scissor, float x, float y, float width, float height) {
  const auto left = static_cast<float>(scissor.offset.x);
  const auto top = static_cast<float>(scissor.offset.y);
  return x < left + static_cast<float>(scissor.extent.width) &&
         y < top + static_cast<float>(scissor.extent.height) && x + width > left &&
         y + height > top;
}

// Extends the last batch by the instance that was just added, or starts a new one.
void AddToBatch(DrawList& list, DrawBatchKind kind, const VkRect2D& scissor, std::size_t instances,
                VkDescriptorSet set = VK_NULL_HANDLE) {
  if (!list.batches.empty()) {
    DrawBatch& last = list.batches.back();
    if (last.kind == kind && last.set == set && last.scissor.offset.x == scissor.offset.x &&
        last.scissor.offset.y == scissor.offset.y &&
        last.scissor.extent.width == scissor.extent.width &&
        last.scissor.extent.height == scissor.extent.height) {
      ++last.count;
      return;
    }
  }
  list.batches.push_back({.kind = kind,
                          .first = static_cast<uint32_t>(instances - 1),
                          .count = 1,
                          .scissor = scissor,
                          .set = set});
}

void AddRect(const Frame& frame, const RoundedRect& source, const VkRect2D& scissor,
             DrawList& list) {
  const float x = source.rect.x * frame.scale;
  const float y = source.rect.y * frame.scale;
  const float w = source.rect.width * frame.scale;
  const float h = source.rect.height * frame.scale;
  const float blur = std::max(source.blur * frame.scale, 0.0F);
  if (w <= 0 || h <= 0 || !Overlaps(scissor, x - blur, y - blur, w + (2 * blur), h + (2 * blur))) {
    return;
  }
  const auto radius = [&](float logical) {
    return std::clamp(logical * frame.scale, 0.0F, std::min(w, h) / 2);
  };
  const Corners corners = source.corners.value_or(Corners::All(source.radius));
  list.rects.push_back({
    .rect = {x, y, w, h},
    .fill = Premultiply(source.fill),
    .border_color = Premultiply(source.border_color),
    .radii = {radius(corners.top_left), radius(corners.top_right), radius(corners.bottom_right),
              radius(corners.bottom_left)},
    .fill_end = Premultiply(source.fill_end.value_or(source.fill)),
    .border_width = std::max(source.border_width * frame.scale, 0.0F),
    .fill_across = source.fill_across ? 1.0F : 0.0F,
    .blur = blur,
  });
  AddToBatch(list, DrawBatchKind::kRect, scissor, list.rects.size());
}

void AddStroke(const Frame& frame, const Stroke& source, const VkRect2D& scissor, DrawList& list) {
  const float from_x = source.from.x * frame.scale;
  const float from_y = source.from.y * frame.scale;
  const float to_x = source.to.x * frame.scale;
  const float to_y = source.to.y * frame.scale;
  const float radius = source.width * frame.scale / 2;
  // Also false for NaN.
  const bool drawable = radius > 0;
  if (!drawable ||
      !Overlaps(scissor, std::min(from_x, to_x) - radius, std::min(from_y, to_y) - radius,
                std::abs(to_x - from_x) + (2 * radius), std::abs(to_y - from_y) + (2 * radius))) {
    return;
  }
  list.strokes.push_back({
    .ends = {from_x, from_y, to_x, to_y},
    .color = Premultiply(source.color),
    .radius = radius,
  });
  AddToBatch(list, DrawBatchKind::kStroke, scissor, list.strokes.size());
}

// A rectangle on whole physical pixels.
struct PixelRect {
  float x;
  float y;
  float width;
  float height;
};

// The UI puts the edges on whole pixels; rounding removes what the division by the scale left.
PixelRect ToPixels(const Rect& rect, float scale) {
  const auto edge = [scale](float length) { return std::floor((length * scale) + 0.5F); };
  const float x = edge(rect.x);
  const float y = edge(rect.y);
  return {.x = x,
          .y = y,
          .width = edge(rect.x + rect.width) - x,
          .height = edge(rect.y + rect.height) - y};
}

// Returns false if the atlas replaced an image, so that the list must be built again.
std::expected<bool, Error> AddPicture(const Frame& frame, const Picture& picture,
                                      const VkRect2D& scissor, GlyphAtlas& atlas,
                                      TextureCache& textures, DrawList& list) {
  if (!picture.bitmap || !(picture.color.alpha > 0)) {
    return true;
  }
  const auto [x, y, width, height] = ToPixels(picture.rect, frame.scale);
  // Also false for NaN.
  const bool drawable = width > 0 && height > 0;
  if (!drawable || !Overlaps(scissor, x, y, width, height)) {
    return true;
  }
  PixelRect clip{};
  float radius = 0;
  if (picture.clip.radius > 0) {
    clip = ToPixels(picture.clip.rect, frame.scale);
    const bool shown = clip.width > 0 && clip.height > 0;
    if (!shown) {
      return true;
    }
    radius = std::min(picture.clip.radius * frame.scale, std::min(clip.width, clip.height) / 2);
  }
  const Bitmap& bitmap = *picture.bitmap;
  const auto [bitmap_width, bitmap_height] = bitmap.size();
  const bool mask = bitmap.format() == BitmapFormat::kMask;
  const std::array<float, 4> color = Premultiply(picture.color);
  const std::array<float, 4> tint =
    mask ? color : std::array{color[3], color[3], color[3], color[3]};
  // A glyph quad reads one texel per fragment, so only a mask of exactly this size can be one. A
  // larger one would take much of the atlas. Its shader knows no corners.
  if (mask && radius == 0 && width == static_cast<float>(bitmap_width) &&
      height == static_cast<float>(bitmap_height) && bitmap_width <= kMaxGlyphSide &&
      bitmap_height <= kMaxGlyphSide) {
    auto found = atlas.FindMask(bitmap);
    if (!found) {
      return std::unexpected(found.error());
    }
    if (found->state == GlyphAtlas::State::kReplaced) {
      return false;
    }
    if (found->state == GlyphAtlas::State::kDraw) {
      const AtlasGlyph& entry = found->glyph;
      list.glyphs.push_back({
        .position = {x, y},
        .size = {width, height},
        .texel = {static_cast<float>(entry.x), static_cast<float>(entry.y)},
        .tint = tint,
      });
      AddToBatch(list, DrawBatchKind::kCoverageGlyph, scissor, list.glyphs.size());
    }
    return true;
  }
  if (VkDescriptorSet set = textures.Find(picture.bitmap); set != VK_NULL_HANDLE) {
    list.pictures.push_back({.position = {x, y},
                             .size = {width, height},
                             .tint = tint,
                             .clip = {clip.x, clip.y, clip.width, clip.height},
                             .radius = radius});
    AddToBatch(list, DrawBatchKind::kPicture, scissor, list.pictures.size(), set);
  }
  return true;
}

// Returns false as `AddPicture` does.
std::expected<bool, Error> AddRun(const Frame& frame, const GlyphRun& run, const VkRect2D& scissor,
                                  GlyphAtlas& atlas, DrawList& list) {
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
  const float left = static_cast<float>(scissor.offset.x) - margin;
  const float top = static_cast<float>(scissor.offset.y) - margin;
  const float right =
    static_cast<float>(scissor.offset.x) + static_cast<float>(scissor.extent.width) + margin;
  const float bottom =
    static_cast<float>(scissor.offset.y) + static_cast<float>(scissor.extent.height) + margin;
  // The frame's own edge needs no exact test: what is past it costs next to nothing.
  const bool clipped = scissor.extent.width < frame.pixel_size.width ||
                       scissor.extent.height < frame.pixel_size.height;
  std::optional<bool> scalable;  // Asked only for a run with a visible glyph.
  for (const Glyph& glyph : run.glyphs) {
    const float x = (run.origin.x + glyph.position.x) * frame.scale;
    const float y = (run.origin.y + glyph.position.y) * frame.scale;
    // Also false for NaN.
    const bool near_clip = x > left && x < right && y > top && y < bottom;
    if (!near_clip) {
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
    const std::array<float, 2> position = {
      static_cast<float>((quarters >> 2) + entry.left),
      static_cast<float>(static_cast<int>(std::lround(y)) + entry.top)};
    if (clipped && !Overlaps(scissor, position[0], position[1], static_cast<float>(entry.width),
                             static_cast<float>(entry.height))) {
      continue;
    }
    list.glyphs.push_back({
      .position = position,
      .size = {static_cast<float>(entry.width), static_cast<float>(entry.height)},
      .texel = {static_cast<float>(entry.x), static_cast<float>(entry.y)},
      .tint = entry.color ? std::array{color[3], color[3], color[3], color[3]} : color,
    });
    AddToBatch(list, entry.color ? DrawBatchKind::kColorGlyph : DrawBatchKind::kCoverageGlyph,
               scissor, list.glyphs.size());
  }
  return true;
}

}  // namespace

std::array<float, 4> Premultiply(const Color& color) {
  return {color.red * color.alpha, color.green * color.alpha, color.blue * color.alpha,
          color.alpha};
}

std::expected<void, Error> BuildDrawList(const Frame& frame, GlyphAtlas& atlas,
                                         TextureCache& textures, DrawList& list) {
  atlas.BeginFrame();
  // Ends, because an image can only grow a few times and is emptied once per frame.
  for (bool complete = false; !complete;) {
    complete = true;
    list.rects.clear();
    list.strokes.clear();
    list.glyphs.clear();
    list.pictures.clear();
    list.batches.clear();
    VkRect2D scissor = Scissor(frame, {});
    for (const FrameItem& item : frame.items) {
      if (const auto* clip = std::get_if<SetClip>(&item)) {
        scissor = Scissor(frame, *clip);
        continue;
      }
      if (scissor.extent.width == 0 || scissor.extent.height == 0) {
        continue;
      }
      if (const auto* rect = std::get_if<RoundedRect>(&item)) {
        AddRect(frame, *rect, scissor, list);
        continue;
      }
      if (const auto* stroke = std::get_if<Stroke>(&item)) {
        AddStroke(frame, *stroke, scissor, list);
        continue;
      }
      const auto* picture = std::get_if<Picture>(&item);
      auto added = picture != nullptr
                     ? AddPicture(frame, *picture, scissor, atlas, textures, list)
                     : AddRun(frame, std::get<GlyphRun>(item), scissor, atlas, list);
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
