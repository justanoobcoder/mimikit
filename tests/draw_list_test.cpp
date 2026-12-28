#include "renderer/draw_list.hpp"

#include <array>
#include <cstdint>
#include <expected>
#include <memory>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/error.hpp"
#include "renderer/glyph_atlas.hpp"
#include "renderer/warnings.hpp"
#include "scene/bitmap.hpp"
#include "scene/frame.hpp"
#include "test_fonts.hpp"
#include "test_frames.hpp"

namespace mimikit {
namespace {

// Places glyphs without images to copy them into.
class FakeAtlas : public GlyphAtlas {
 public:
  explicit FakeAtlas(Warnings& warnings) : GlyphAtlas(4096, warnings) {}

  using GlyphAtlas::pending;

  uint32_t largest_image = 4096;  // A larger one cannot be made, as without video memory.

 private:
  std::expected<void, Error> ReplaceImage(bool /*color*/, uint32_t side) override {
    if (side > largest_image) {
      return std::unexpected(Error{"out of memory"});
    }
    return {};
  }
};

// Adds masks of their own until one does not simply go into the image.
GlyphAtlas::State FillUp(FakeAtlas& atlas) {
  constexpr PixelSize kSize{200, 200};
  for (int i = 0; i < 100; ++i) {
    const auto found = atlas.FindMask(*Mask(kSize, std::vector<uint8_t>(40'000, 255)));
    REQUIRE(found.has_value());
    if (found->state != GlyphAtlas::State::kDraw) {
      return found->state;
    }
  }
  return GlyphAtlas::State::kDraw;
}

TEST_CASE("an atlas that cannot grow is emptied once a frame, then leaves glyphs out") {
  Warnings warnings;
  FakeAtlas atlas(warnings);
  atlas.largest_image = 512;
  atlas.BeginFrame();
  CHECK(FillUp(atlas) == GlyphAtlas::State::kReplaced);
  CHECK(atlas.stats().coverage_side == 512);
  CHECK(FillUp(atlas) == GlyphAtlas::State::kSkip);
  CHECK(atlas.stats().dropped == 1);
  atlas.BeginFrame();
  CHECK(FillUp(atlas) == GlyphAtlas::State::kReplaced);
  CHECK_FALSE(warnings.Take().empty());
}

TEST_CASE("an atlas that cannot get any new image keeps what it has") {
  Warnings warnings;
  FakeAtlas atlas(warnings);
  const auto first = Mask({200, 200}, std::vector<uint8_t>(40'000, 255));
  REQUIRE(atlas.FindMask(*first).has_value());
  atlas.largest_image = 0;
  atlas.BeginFrame();
  CHECK(FillUp(atlas) == GlyphAtlas::State::kSkip);
  CHECK(atlas.stats().dropped == 1);
  CHECK(atlas.stats().replacements == 0);
  const auto found = atlas.FindMask(*first);
  REQUIRE(found.has_value());
  CHECK(found->state == GlyphAtlas::State::kDraw);
  CHECK(FillUp(atlas) == GlyphAtlas::State::kSkip);
  // One cause, one warning.
  const std::vector<Error> said = warnings.Take();
  REQUIRE(said.size() == 1);
  CHECK(said.front().message == "the glyph atlas cannot get a new image: out of memory");
}

TEST_CASE("the pixels on their way into a replaced image are not uploaded") {
  Warnings warnings;
  FakeAtlas atlas(warnings);
  atlas.BeginFrame();
  REQUIRE(FillUp(atlas) == GlyphAtlas::State::kReplaced);
  CHECK(atlas.pending().empty());
}

TEST_CASE("an atlas without any image fails") {
  Warnings warnings;
  FakeAtlas atlas(warnings);
  atlas.largest_image = 0;
  atlas.BeginFrame();
  CHECK_FALSE(atlas.FindMask(*Mask({4, 4}, std::vector<uint8_t>(16, 255))).has_value());
}

class FakeTextures : public PictureTextures {
 public:
  bool Find(const std::shared_ptr<const Bitmap>& /*bitmap*/) override { return true; }
};

TEST_CASE("only what is drawn under another clip starts a batch") {
  Warnings warnings;
  FakeAtlas atlas(warnings);
  FakeTextures textures;
  const auto font = LoadTestFont("DejaVuSans.ttf");
  const RoundedRect box{.rect = {0, 0, 8, 8}, .fill = kRed};
  DrawList list;

  // Nothing under the clips: outside them, or a clip that is empty or replaced at once.
  Frame frame = TextFrame({box, SetClip{Rect{32, 32, 16, 16}}, box, Run(font, kDejaVuM, 8, {0, 8}),
                           SetClip{Rect{}}, box, Run(font, kDejaVuM, 8, {0, 8}),
                           SetClip{Rect{0, 0, 1, 1}}, SetClip{}, box});
  REQUIRE(BuildDrawList(frame, atlas, textures, list).has_value());
  REQUIRE(list.batches.size() == 1);
  CHECK(list.batches[0].count == 2);
  CHECK(list.glyphs.empty());

  // A glyph near the clip but outside it is rasterized, as its size is not known before.
  frame.items = {SetClip{Rect{32, 32, 16, 16}}, Run(font, kDejaVuM, 8, {20, 40})};
  REQUIRE(BuildDrawList(frame, atlas, textures, list).has_value());
  CHECK(list.glyphs.empty());
  CHECK(list.batches.empty());

  frame.items = {box, SetClip{Rect{0, 0, 4, 4}}, box, box, SetClip{}, box};
  REQUIRE(BuildDrawList(frame, atlas, textures, list).has_value());
  REQUIRE(list.batches.size() == 3);
  CHECK(list.batches[1].first == 1);
  CHECK(list.batches[1].count == 2);
  CHECK(list.batches[1].clip.scissor.width == 4);
  CHECK(list.batches[2].clip.scissor.width == 64);
}

TEST_CASE("the round corners of a clip are in physical pixels, and start a batch") {
  Warnings warnings;
  FakeAtlas atlas(warnings);
  FakeTextures textures;
  const RoundedRect box{.rect = {0, 0, 8, 8}, .fill = kRed};
  const Rect area{0, 0, 16, 8};
  DrawList list;
  Frame frame = TextFrame(
    {SetClip{.rect = area}, box,
     SetClip{.rect = area, .round = SetClip::Round{.rect = area, .corners = {.top_left = 3}}}, box,
     // Without a radius it is as no clip at the corners.
     SetClip{.rect = area}, box, SetClip{.rect = area, .round = SetClip::Round{.rect = area}},
     box});
  frame.scale = 2;
  REQUIRE(BuildDrawList(frame, atlas, textures, list).has_value());
  REQUIRE(list.batches.size() == 3);
  CHECK(list.batches[0].clip.radii == std::array<float, 4>{});
  CHECK(list.batches[1].clip.radii == std::array<float, 4>{6, 0, 0, 0});
  CHECK(list.batches[1].clip.rect == std::array<float, 4>{0, 0, 32, 16});
  CHECK(list.batches[2].count == 2);
}

TEST_CASE("a group is drawn into a layer, unless there is nothing in it") {
  Warnings warnings;
  FakeAtlas atlas(warnings);
  FakeTextures textures;
  const RoundedRect box{.rect = {0, 0, 8, 8}, .fill = kRed};
  using enum DrawBatchKind;
  DrawList list;
  const auto kinds = [&list] {
    std::vector<DrawBatchKind> all;
    all.reserve(list.batches.size());
    for (const DrawBatch& batch : list.batches) {
      all.push_back(batch.kind);
    }
    return all;
  };
  // Empty, also where the clip or another group is.
  Frame frame =
    TextFrame({box, GroupStart{0.5F}, GroupEnd{}, GroupStart{0.5F}, GroupStart{0.5F}, GroupEnd{},
               GroupEnd{}, SetClip{Rect{}}, GroupStart{0.5F}, box, GroupEnd{}, SetClip{}, box});
  REQUIRE(BuildDrawList(frame, atlas, textures, list).has_value());
  CHECK(kinds() == std::vector{kRect});
  CHECK(list.layers == 0);

  frame.items = {SetClip{Rect{4, 4, 8, 8}},
                 GroupStart{0.5F},
                 box,
                 GroupStart{0.25F},
                 box,
                 GroupEnd{},
                 GroupEnd{},
                 GroupStart{1},
                 box,
                 GroupEnd{}};
  REQUIRE(BuildDrawList(frame, atlas, textures, list).has_value());
  CHECK(kinds() == std::vector{kGroupStart, kRect, kGroupStart, kRect, kGroupEnd, kGroupEnd,
                               kGroupStart, kRect, kGroupEnd});
  CHECK(list.layers == 2);
  CHECK(list.batches[2].layer == 1);
  CHECK(list.batches[4].layer == 1);
  CHECK(list.batches[5].layer == 0);
  CHECK(list.batches[5].clip.scissor == PixelArea{.x = 4, .y = 4, .width = 8, .height = 8});
  REQUIRE(list.pictures.size() == 3);
  CHECK(list.pictures[0].tint[3] == 0.25F);
  CHECK(list.pictures[1].tint[3] == 0.5F);
  CHECK(list.pictures[0].size == std::array<float, 2>{64, 64});
}

TEST_CASE("a stroke outside of the clip is not in the draw list") {
  const Stroke stroke{{4, 4}, {28, 28}, 6, kRed};
  Warnings warnings;
  FakeAtlas atlas(warnings);
  FakeTextures textures;
  DrawList list;
  // Beyond the frame on each side, then in the frame but outside the clip.
  Frame frame = TextFrame({Stroke{{-9, 0}, {-4, 9}, 6, kRed}, Stroke{{0, -9}, {9, -4}, 6, kRed},
                           Stroke{{68, 0}, {70, 9}, 6, kRed}, Stroke{{0, 68}, {9, 70}, 6, kRed},
                           SetClip{Rect{40, 40, 8, 8}}, stroke});
  REQUIRE(BuildDrawList(frame, atlas, textures, list).has_value());
  CHECK(list.strokes.empty());
  CHECK(list.batches.empty());
  // Only its round end is in the frame; neighbours share a batch.
  frame.items = {Stroke{{-9, 8}, {-2, 8}, 6, kRed}, stroke};
  REQUIRE(BuildDrawList(frame, atlas, textures, list).has_value());
  REQUIRE(list.batches.size() == 1);
  CHECK(list.batches[0].count == 2);
}

}  // namespace
}  // namespace mimikit
