#include "text/glyph_rasterizer.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <string>

#include <doctest/doctest.h>

#include "font_file.hpp"

namespace mimikit {
namespace {

// Glyph ids of the fixed fonts.
constexpr uint32_t kDejaVuSpace = 3;
constexpr uint32_t kDejaVuM = 48;
constexpr uint32_t kInterM = 292;
constexpr uint32_t kEmojiGrinning = 883;
constexpr uint32_t kWeight = 0x77676874;  // 'wght'

std::unique_ptr<GlyphRasterizer> MakeRasterizer() {
  auto rasterizer = GlyphRasterizer::Create();
  REQUIRE(rasterizer.has_value());
  return std::move(*rasterizer);
}

GlyphBitmap Rasterize(GlyphRasterizer& rasterizer, const std::shared_ptr<const FontFace>& face,
                      uint32_t glyph, float size, int quarter = 0) {
  auto bitmap = rasterizer.Rasterize(face, glyph, size, quarter);
  const std::string error = bitmap ? "" : bitmap.error().message;
  REQUIRE_MESSAGE(bitmap.has_value(), error);
  CHECK(bitmap->pixels.size() ==
        std::size_t{bitmap->size.width} * bitmap->size.height * (bitmap->color ? 4 : 1));
  return std::move(*bitmap);
}

int Sum(const GlyphBitmap& bitmap) {
  int sum = 0;
  for (const uint8_t value : bitmap.pixels) {
    sum += value;
  }
  return sum;
}

TEST_CASE("an outline glyph is coverage of a plausible size") {
  const auto rasterizer = MakeRasterizer();
  const auto face = LoadTestFont("DejaVuSans.ttf");
  const GlyphBitmap m = Rasterize(*rasterizer, face, kDejaVuM, 40);
  CHECK_FALSE(m.color);
  CHECK(m.size.width >= 25);
  CHECK(m.size.width <= 36);
  CHECK(m.size.height >= 28);
  CHECK(m.size.height <= 32);
  CHECK(m.top <= -28);
  CHECK(m.left >= 0);
  CHECK(*std::ranges::max_element(m.pixels) == 255);
  CHECK(rasterizer->IsScalable(face).value());
}

TEST_CASE("a subpixel position shifts the outline") {
  const auto rasterizer = MakeRasterizer();
  const auto face = LoadTestFont("Inter.ttc");
  const GlyphBitmap whole = Rasterize(*rasterizer, face, kInterM, 14);
  const GlyphBitmap half = Rasterize(*rasterizer, face, kInterM, 14, 2);
  CHECK((whole.pixels != half.pixels));
  // The same ink in another place, and the shift does not stick to the face.
  CHECK(std::abs(Sum(whole) - Sum(half)) < Sum(whole) / 20);
  CHECK((Rasterize(*rasterizer, face, kInterM, 14).pixels == whole.pixels));
}

TEST_CASE("a space has no pixels") {
  const auto rasterizer = MakeRasterizer();
  const GlyphBitmap space =
    Rasterize(*rasterizer, LoadTestFont("DejaVuSans.ttf"), kDejaVuSpace, 20);
  CHECK(space.size == PixelSize{});
  CHECK(space.pixels.empty());
}

TEST_CASE("a color bitmap glyph is scaled from its strike") {
  const auto rasterizer = MakeRasterizer();
  const auto face = LoadTestFont("NotoColorEmoji.ttf");
  CHECK_FALSE(rasterizer->IsScalable(face).value());
  const GlyphBitmap emoji = Rasterize(*rasterizer, face, kEmojiGrinning, 32);
  REQUIRE(emoji.color);
  // The strike is 136x128 at 109 pixels per em.
  CHECK(emoji.size == PixelSize{40, 38});
  CHECK(emoji.top < -25);
  const std::size_t center =
    ((emoji.size.height / 2) * emoji.size.width + emoji.size.width / 2) * 4;
  CHECK(emoji.pixels[center + 3] == 255);
  CHECK(emoji.pixels[center] > emoji.pixels[center + 2]);  // Yellow: red over blue.
  CHECK(emoji.pixels[3] == 0);                             // The corner is transparent.
  // Also scaled up.
  CHECK(Rasterize(*rasterizer, face, kEmojiGrinning, 218).size == PixelSize{272, 256});
}

TEST_CASE("variations change a variable font") {
  const auto rasterizer = MakeRasterizer();
  const auto thin = LoadTestFont("InterVariable.ttf", {.variations = {{kWeight, 100}}});
  const auto black = LoadTestFont("InterVariable.ttf", {.variations = {{kWeight, 900}}});
  CHECK(Sum(Rasterize(*rasterizer, black, kInterM, 40)) >
        Sum(Rasterize(*rasterizer, thin, kInterM, 40)) * 3 / 2);
}

TEST_CASE("a huge glyph is an error") {
  const auto rasterizer = MakeRasterizer();
  const auto face = LoadTestFont("DejaVuSans.ttf");
  for (const float size : {2000.0F, 1e9F}) {
    CHECK_FALSE(rasterizer->Rasterize(face, kDejaVuM, size, 0).has_value());
  }
  CHECK_FALSE(
    rasterizer->Rasterize(LoadTestFont("NotoColorEmoji.ttf"), kEmojiGrinning, 1000, 0).has_value());
}

TEST_CASE("a broken font is an error") {
  const auto rasterizer = MakeRasterizer();
  static constexpr std::array<std::byte, 64> kGarbage{};
  const auto face = FontFace::Create(kGarbage, {}, {.name = "garbage"});
  // Twice: the second time answers from memory.
  for (int i = 0; i < 2; ++i) {
    CHECK_FALSE(rasterizer->IsScalable(face).has_value());
    CHECK_FALSE(rasterizer->Rasterize(face, 1, 20, 0).has_value());
  }
}

TEST_CASE("an unused face is forgotten") {
  const auto rasterizer = MakeRasterizer();
  int released = 0;
  const auto source = LoadTestFont("DejaVuSans.ttf");
  auto face = FontFace::Create(source->data(), [&released] { ++released; }, {});
  Rasterize(*rasterizer, face, kDejaVuM, 12);
  rasterizer->ForgetUnused();
  CHECK(released == 0);
  face.reset();
  CHECK(released == 0);
  rasterizer->ForgetUnused();
  CHECK(released == 1);
}

}  // namespace
}  // namespace mimikit
