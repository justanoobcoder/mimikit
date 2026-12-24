#include "renderer/draw_list.hpp"

#include <cstdint>
#include <expected>
#include <memory>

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

 private:
  std::expected<void, Error> ReplaceImage(bool /*color*/, uint32_t /*side*/) override { return {}; }
};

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
  CHECK(list.batches[1].scissor.width == 4);
  CHECK(list.batches[2].scissor.width == 64);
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
