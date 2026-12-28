#include "renderer/draw_list.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <variant>

#include "renderer/glyph_atlas.hpp"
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
PixelArea Scissor(const Frame& frame, const SetClip& clip) {
  const auto [width, height] = frame.pixel_size;
  if (!clip.rect) {
    return {.width = width, .height = height};
  }
  const Rect& rect = *clip.rect;
  const uint32_t left = NearestEdge(rect.x * frame.scale, width);
  const uint32_t top = NearestEdge(rect.y * frame.scale, height);
  const uint32_t right = NearestEdge((rect.x + rect.width) * frame.scale, width);
  const uint32_t bottom = NearestEdge((rect.y + rect.height) * frame.scale, height);
  return {
    .x = left,
    .y = top,
    .width = std::max(left, right) - left,
    .height = std::max(top, bottom) - top,
  };
}

// Returns whether the area covers some of the scissor. False for NaN.
bool Overlaps(const PixelArea& scissor, float x, float y, float width, float height) {
  const auto left = static_cast<float>(scissor.x);
  const auto top = static_cast<float>(scissor.y);
  return x < left + static_cast<float>(scissor.width) &&
         y < top + static_cast<float>(scissor.height) && x + width > left && y + height > top;
}

// A rectangle on whole physical pixels.
struct PixelRect {
  float x = 0;
  float y = 0;
  float width = 0;
  float height = 0;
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

// Returns the radii in physical pixels, for a box of these sides.
std::array<float, 4> Radii(const Corners& corners, float scale, float width, float height) {
  const auto radius = [=](float logical) {
    return std::clamp(logical * scale, 0.0F, std::min(width, height) / 2);
  };
  return {radius(corners.top_left), radius(corners.top_right), radius(corners.bottom_right),
          radius(corners.bottom_left)};
}

BatchClip ToBatchClip(const Frame& frame, const SetClip& source) {
  BatchClip clip{.scissor = Scissor(frame, source)};
  if (source.round) {
    const auto [x, y, width, height] = ToPixels(source.round->rect, frame.scale);
    // Also false for NaN.
    const bool drawable = width > 0 && height > 0;
    const std::array<float, 4> radii =
      drawable ? Radii(source.round->corners, frame.scale, width, height) : clip.radii;
    if (radii != clip.radii) {
      clip.rect = {x, y, width, height};
      clip.radii = radii;
    }
  }
  return clip;
}

// Extends the last batch by the instance that was just added, or starts a new one.
void AddToBatch(DrawList& list, DrawBatchKind kind, const BatchClip& clip, std::size_t instances,
                uint64_t picture = 0) {
  if (!list.batches.empty()) {
    DrawBatch& last = list.batches.back();
    if (last.kind == kind && last.picture == picture && last.clip == clip) {
      ++last.count;
      return;
    }
  }
  list.batches.push_back({.kind = kind,
                          .first = static_cast<uint32_t>(instances - 1),
                          .count = 1,
                          .clip = clip,
                          .picture = picture});
}

void AddRect(const Frame& frame, const RoundedRect& source, const BatchClip& clip, DrawList& list) {
  const float x = source.rect.x * frame.scale;
  const float y = source.rect.y * frame.scale;
  const float w = source.rect.width * frame.scale;
  const float h = source.rect.height * frame.scale;
  const float blur = std::max(source.blur * frame.scale, 0.0F);
  if (w <= 0 || h <= 0 ||
      !Overlaps(clip.scissor, x - blur, y - blur, w + (2 * blur), h + (2 * blur))) {
    return;
  }
  list.rects.push_back({
    .rect = {x, y, w, h},
    .fill = Premultiply(source.fill),
    .border_color = Premultiply(source.border_color),
    .radii = Radii(source.corners.value_or(Corners::All(source.radius)), frame.scale, w, h),
    .fill_end = Premultiply(source.fill_end.value_or(source.fill)),
    .border_width = std::max(source.border_width * frame.scale, 0.0F),
    .fill_across = source.fill_across ? 1.0F : 0.0F,
    .blur = blur,
  });
  AddToBatch(list, DrawBatchKind::kRect, clip, list.rects.size());
}

void AddStroke(const Frame& frame, const Stroke& source, const BatchClip& clip, DrawList& list) {
  const float from_x = source.from.x * frame.scale;
  const float from_y = source.from.y * frame.scale;
  const float to_x = source.to.x * frame.scale;
  const float to_y = source.to.y * frame.scale;
  const float radius = source.width * frame.scale / 2;
  // Also false for NaN.
  const bool drawable = radius > 0;
  if (!drawable ||
      !Overlaps(clip.scissor, std::min(from_x, to_x) - radius, std::min(from_y, to_y) - radius,
                std::abs(to_x - from_x) + (2 * radius), std::abs(to_y - from_y) + (2 * radius))) {
    return;
  }
  list.strokes.push_back({
    .ends = {from_x, from_y, to_x, to_y},
    .color = Premultiply(source.color),
    .radius = radius,
  });
  AddToBatch(list, DrawBatchKind::kStroke, clip, list.strokes.size());
}

// Returns false if the atlas replaced an image, so that the list must be built again.
std::expected<bool, Error> AddPicture(const Frame& frame, const Picture& picture,
                                      const BatchClip& clip, GlyphAtlas& atlas,
                                      PictureTextures& textures, DrawList& list) {
  if (!picture.bitmap || !(picture.color.alpha > 0)) {
    return true;
  }
  const auto [x, y, width, height] = ToPixels(picture.rect, frame.scale);
  // Also false for NaN.
  const bool drawable = width > 0 && height > 0;
  if (!drawable || !Overlaps(clip.scissor, x, y, width, height)) {
    return true;
  }
  PixelRect corners{};
  float radius = 0;
  if (picture.clip.radius > 0) {
    corners = ToPixels(picture.clip.rect, frame.scale);
    const bool shown = corners.width > 0 && corners.height > 0;
    if (!shown) {
      return true;
    }
    radius =
      std::min(picture.clip.radius * frame.scale, std::min(corners.width, corners.height) / 2);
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
      AddToBatch(list, DrawBatchKind::kCoverageGlyph, clip, list.glyphs.size());
    }
    return true;
  }
  if (textures.Find(picture.bitmap)) {
    list.pictures.push_back({.position = {x, y},
                             .size = {width, height},
                             .tint = tint,
                             .clip = {corners.x, corners.y, corners.width, corners.height},
                             .radius = radius});
    AddToBatch(list, DrawBatchKind::kPicture, clip, list.pictures.size(), bitmap.id());
  }
  return true;
}

// Begins the group in as many others as there are `groups`, which it joins.
void StartGroup(const GroupStart& start, const BatchClip& clip, std::vector<float>& groups,
                DrawList& list) {
  list.batches.push_back({.kind = DrawBatchKind::kGroupStart,
                          .clip = {.scissor = clip.scissor},
                          .layer = static_cast<uint32_t>(groups.size())});
  groups.push_back(std::clamp(start.opacity, 0.0F, 1.0F));
}

// Ends the innermost one, or drops it if there is nothing in it.
void EndGroup(const Frame& frame, const BatchClip& clip, std::vector<float>& groups,
              DrawList& list) {
  const float opacity = groups.back();
  groups.pop_back();
  if (list.batches.back().kind == DrawBatchKind::kGroupStart) {
    list.batches.pop_back();
    return;
  }
  list.pictures.push_back({.size = {static_cast<float>(frame.pixel_size.width),
                                    static_cast<float>(frame.pixel_size.height)},
                           .tint = {opacity, opacity, opacity, opacity}});
  // The corners of the clip have cut what is in the layer.
  list.batches.push_back({.kind = DrawBatchKind::kGroupEnd,
                          .first = static_cast<uint32_t>(list.pictures.size() - 1),
                          .count = 1,
                          .clip = {.scissor = clip.scissor},
                          .layer = static_cast<uint32_t>(groups.size())});
  list.layers = std::max(list.layers, static_cast<uint32_t>(groups.size() + 1));
}

// Returns false as `AddPicture` does.
std::expected<bool, Error> AddRun(const Frame& frame, const GlyphRun& run, const BatchClip& clip,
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
  const PixelArea& scissor = clip.scissor;
  // Generous, because the glyph's extent is only known once it is rasterized.
  const float margin = 3 * size;
  const float left = static_cast<float>(scissor.x) - margin;
  const float top = static_cast<float>(scissor.y) - margin;
  const float right = static_cast<float>(scissor.x) + static_cast<float>(scissor.width) + margin;
  const float bottom = static_cast<float>(scissor.y) + static_cast<float>(scissor.height) + margin;
  // The frame's own edge needs no exact test: what is past it costs next to nothing.
  const bool clipped =
    scissor.width < frame.pixel_size.width || scissor.height < frame.pixel_size.height;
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
    AddToBatch(list, entry.color ? DrawBatchKind::kColorGlyph : DrawBatchKind::kCoverageGlyph, clip,
               list.glyphs.size());
  }
  return true;
}

}  // namespace

std::array<float, 4> Premultiply(const Color& color) {
  return {color.red * color.alpha, color.green * color.alpha, color.blue * color.alpha,
          color.alpha};
}

std::expected<void, Error> BuildDrawList(const Frame& frame, GlyphAtlas& atlas,
                                         PictureTextures& textures, DrawList& list) {
  atlas.BeginFrame();
  // Ends, because an image can only grow a few times and is emptied once per frame.
  for (bool complete = false; !complete;) {
    complete = true;
    list.rects.clear();
    list.strokes.clear();
    list.glyphs.clear();
    list.pictures.clear();
    list.batches.clear();
    list.layers = 0;
    std::vector<float> groups;  // The opacity of each that has begun.
    BatchClip clip = ToBatchClip(frame, {});
    for (const FrameItem& item : frame.items) {
      if (const auto* set = std::get_if<SetClip>(&item)) {
        clip = ToBatchClip(frame, *set);
        continue;
      }
      if (const auto* start = std::get_if<GroupStart>(&item)) {
        StartGroup(*start, clip, groups, list);
        continue;
      }
      if (std::holds_alternative<GroupEnd>(item)) {
        EndGroup(frame, clip, groups, list);
        continue;
      }
      if (clip.scissor.width == 0 || clip.scissor.height == 0) {
        continue;
      }
      if (const auto* rect = std::get_if<RoundedRect>(&item)) {
        AddRect(frame, *rect, clip, list);
        continue;
      }
      if (const auto* stroke = std::get_if<Stroke>(&item)) {
        AddStroke(frame, *stroke, clip, list);
        continue;
      }
      const auto* picture = std::get_if<Picture>(&item);
      auto added = picture != nullptr ? AddPicture(frame, *picture, clip, atlas, textures, list)
                                      : AddRun(frame, std::get<GlyphRun>(item), clip, atlas, list);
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
