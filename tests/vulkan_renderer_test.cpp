#include "renderer/vulkan/vulkan_renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <doctest/doctest.h>
#include <vulkan/vulkan.h>

// Beside the renderer's headers, so that a type name used by both fails to compile.
#include "mimikit/signal.hpp"
#include "renderer/vulkan/device.hpp"
#include "renderer/vulkan/draw_list.hpp"
#include "renderer/vulkan/frame_slot.hpp"
#include "renderer/vulkan/glyph_atlas.hpp"
#include "renderer/vulkan/memory.hpp"
#include "renderer/vulkan/offscreen.hpp"
#include "renderer/vulkan/pipeline.hpp"
#include "renderer/vulkan/texture_cache.hpp"
#include "test_fonts.hpp"
#include "text/glyph_rasterizer.hpp"
#include "validated_renderer.hpp"

namespace mimikit {
namespace {

using Pixel = std::array<int, 4>;

constexpr Color kRed{1, 0, 0, 1};
constexpr Color kGreen{0, 1, 0, 1};
constexpr Color kBlue{0, 0, 1, 1};
constexpr Color kWhite{1, 1, 1, 1};
constexpr Color kClear{0, 0, 0, 0};
constexpr Pixel kRedPixel{255, 0, 0, 255};
constexpr Pixel kGreenPixel{0, 255, 0, 255};
constexpr Pixel kWhitePixel{255, 255, 255, 255};

Pixel At(const Snapshot& image, uint32_t x, uint32_t y) {
  const std::size_t offset = ((std::size_t{y} * image.size.width) + x) * 4;
  return {image.rgba.at(offset), image.rgba.at(offset + 1), image.rgba.at(offset + 2),
          image.rgba.at(offset + 3)};
}

// Allows for the GPU's rounding to 8 bits.
void CheckPixel(const Snapshot& image, uint32_t x, uint32_t y, const Pixel& expected) {
  const Pixel actual = At(image, x, y);
  CAPTURE(x);
  CAPTURE(y);
  for (std::size_t channel = 0; channel < expected.size(); ++channel) {
    CAPTURE(channel);
    CHECK(actual.at(channel) >= expected.at(channel) - 1);
    CHECK(actual.at(channel) <= expected.at(channel) + 1);
  }
}

Frame MakeFrame(uint32_t width, uint32_t height, const Color& background,
                std::vector<RoundedRect> rects) {
  return {
    .pixel_size = {width, height}, .background = background, .items = {rects.begin(), rects.end()}};
}

// The top left corner of the i-th cell in a grid of 50 columns of 4x4 pixels.
std::pair<uint32_t, uint32_t> Cell(uint32_t i) {
  const uint32_t column = i % 50;
  const uint32_t row = i / 50;
  return {column * 4, row * 4};
}

TEST_CASE("an empty frame is the premultiplied background") {
  const ValidatedRenderer renderer;
  const Snapshot opaque = renderer.Draw(MakeFrame(8, 4, {0.2F, 0.4F, 0.6F, 1}, {}));
  CheckPixel(opaque, 0, 0, {51, 102, 153, 255});
  CheckPixel(opaque, 7, 3, {51, 102, 153, 255});
  const Snapshot translucent = renderer.Draw(MakeFrame(8, 4, {1, 0.4F, 0, 0.5F}, {}));
  CheckPixel(translucent, 3, 2, {128, 51, 0, 128});
}

TEST_CASE("a rectangle has a fill, round corners and antialiased edges") {
  const ValidatedRenderer renderer;
  const Snapshot image = renderer.Draw(
    MakeFrame(64, 48, kWhite, {{.rect = {10, 10, 40, 30}, .radius = 10, .fill = kRed}}));
  CheckPixel(image, 30, 25, kRedPixel);
  CheckPixel(image, 30, 10, kRedPixel);
  CheckPixel(image, 10, 25, kRedPixel);
  CheckPixel(image, 30, 9, kWhitePixel);
  CheckPixel(image, 50, 25, kWhitePixel);
  CheckPixel(image, 10, 10, kWhitePixel);
  CheckPixel(image, 49, 39, kWhitePixel);
  // The arc of the top left corner crosses this pixel.
  const Pixel edge = At(image, 12, 13);
  CHECK(edge.at(1) > 20);
  CHECK(edge.at(1) < 235);

  // A straight edge through the middle of a pixel covers half of it.
  const Snapshot half =
    renderer.Draw(MakeFrame(32, 32, kClear, {{.rect = {10.5F, 4, 10, 10}, .fill = kRed}}));
  CheckPixel(half, 10, 8, {128, 0, 0, 128});
  CheckPixel(half, 11, 8, kRedPixel);
  CheckPixel(half, 9, 8, {0, 0, 0, 0});
}

TEST_CASE("the radius is at most half of the shorter side") {
  const ValidatedRenderer renderer;
  const Snapshot image = renderer.Draw(
    MakeFrame(48, 32, kWhite, {{.rect = {4, 4, 40, 20}, .radius = 1000, .fill = kRed}}));
  CheckPixel(image, 24, 4, kRedPixel);
  CheckPixel(image, 5, 14, kRedPixel);
  CheckPixel(image, 5, 5, kWhitePixel);
}

TEST_CASE("the border is inside the rectangle, over the fill") {
  const ValidatedRenderer renderer;
  const Snapshot image = renderer.Draw(MakeFrame(
    64, 48, kWhite,
    {{.rect = {10, 10, 40, 30}, .fill = kRed, .border_width = 4, .border_color = kGreen}}));
  CheckPixel(image, 9, 25, kWhitePixel);
  CheckPixel(image, 10, 25, kGreenPixel);
  CheckPixel(image, 13, 25, kGreenPixel);
  CheckPixel(image, 14, 25, kRedPixel);
  CheckPixel(image, 30, 25, kRedPixel);
  CheckPixel(image, 30, 39, kGreenPixel);

  const Snapshot translucent = renderer.Draw(MakeFrame(
    32, 32, kClear,
    {{.rect = {0, 0, 32, 32}, .fill = kRed, .border_width = 4, .border_color = {0, 0, 1, 0.5F}}}));
  CheckPixel(translucent, 1, 16, {127, 0, 128, 255});
}

TEST_CASE("a fill with an end color goes evenly from the top to the bottom") {
  const ValidatedRenderer renderer;
  for (const float scale : {1.0F, 1.25F}) {
    CAPTURE(scale);
    // 40x20 pixels at (10, 10).
    Frame frame = MakeFrame(64, 48, kWhite,
                            {{.rect = {10 / scale, 10 / scale, 40 / scale, 20 / scale},
                              .radius = 8 / scale,
                              .fill = kRed,
                              .fill_end = kBlue}});
    frame.scale = scale;
    const Snapshot image = renderer.Draw(frame);
    for (const uint32_t row : {0U, 7U, 19U}) {
      const int down = static_cast<int>(std::lround((static_cast<float>(row) + 0.5F) * 255 / 20));
      CheckPixel(image, 30, 10 + row, {255 - down, 0, down, 255});
      CheckPixel(image, 40, 10 + row, {255 - down, 0, down, 255});
    }
    CheckPixel(image, 30, 9, kWhitePixel);
    CheckPixel(image, 30, 30, kWhitePixel);
    CheckPixel(image, 10, 10, kWhitePixel);
  }
}

TEST_CASE("a fill with an end color can go from the left to the right") {
  const ValidatedRenderer renderer;
  // 20x40 pixels at (10, 4).
  const Snapshot image = renderer.Draw(
    MakeFrame(40, 48, kWhite,
              {{.rect = {10, 4, 20, 40}, .fill = kRed, .fill_end = kBlue, .fill_across = true}}));
  for (const uint32_t column : {0U, 7U, 19U}) {
    const int way = static_cast<int>(std::lround((static_cast<float>(column) + 0.5F) * 255 / 20));
    CheckPixel(image, 10 + column, 5, {255 - way, 0, way, 255});
    CheckPixel(image, 10 + column, 42, {255 - way, 0, way, 255});
  }
}

TEST_CASE("a blurred rectangle fades across its outline, also outside of it") {
  const ValidatedRenderer renderer;
  // 40x40 pixels at (20, 20), which fade from 8 inside to 8 outside.
  Frame frame = MakeFrame(80, 80, kClear, {{.rect = {10, 10, 20, 20}, .fill = kRed, .blur = 4}});
  frame.scale = 2;
  const Snapshot image = renderer.Draw(frame);
  CheckPixel(image, 40, 40, kRedPixel);
  CheckPixel(image, 40, 11, {0, 0, 0, 0});
  const auto alpha = [&image](uint32_t x, uint32_t y) {
    return static_cast<int>(image.rgba[(((y * image.size.width) + x) * 4) + 3]);
  };
  for (uint32_t row = 12; row < 28; ++row) {
    CAPTURE(row);
    CHECK(alpha(40, row) < alpha(40, row + 1));
    CHECK(std::abs(alpha(40, row) + alpha(40, 39 - row) - 255) <= 2);
    CHECK(alpha(40, row) == alpha(40, 79 - row));
    CHECK(alpha(40, row) == alpha(row, 40));
  }
  // Only its outside is in this clip.
  frame.items = {SetClip{.rect = Rect{0, 0, 40, 9}},
                 RoundedRect{.rect = {10, 10, 20, 20}, .fill = kRed, .blur = 4}};
  const Snapshot clipped = renderer.Draw(frame);
  CHECK(clipped.rgba[(((17 * 80) + 40) * 4) + 3] > 0);
}

TEST_CASE("a gradient is between premultiplied colors, under the border") {
  const ValidatedRenderer renderer;
  const Snapshot image = renderer.Draw(MakeFrame(32, 16, kClear,
                                                 {{.rect = {0, 0, 32, 16},
                                                   .fill = kRed,
                                                   .border_width = 2,
                                                   .border_color = kGreen,
                                                   .fill_end = Color{0, 0, 1, 0}}}));
  CheckPixel(image, 16, 0, kGreenPixel);
  CheckPixel(image, 16, 15, kGreenPixel);
  // 7.5 of 16 down: the clear end adds no blue.
  CheckPixel(image, 16, 7, {135, 0, 0, 135});
}

TEST_CASE("rectangles are painted in order and blended with their alpha") {
  const ValidatedRenderer renderer;
  const Snapshot image =
    renderer.Draw(MakeFrame(48, 32, kClear,
                            {{.rect = {0, 0, 24, 24}, .fill = kRed},
                             {.rect = {8, 8, 24, 24}, .fill = kGreen},
                             {.rect = {16, 0, 32, 32}, .fill = {0, 0, 1, 0.5F}}}));
  CheckPixel(image, 4, 4, kRedPixel);
  CheckPixel(image, 12, 12, kGreenPixel);
  CheckPixel(image, 20, 4, {127, 0, 128, 255});
  CheckPixel(image, 20, 12, {0, 127, 128, 255});
  CheckPixel(image, 40, 4, {0, 0, 128, 128});
}

TEST_CASE("rectangles keep their order around a glyph run") {
  const ValidatedRenderer renderer;
  Frame frame = MakeFrame(16, 16, kClear, {});
  frame.items = {RoundedRect{.rect = {0, 0, 16, 16}, .fill = kRed}, GlyphRun{},
                 RoundedRect{.rect = {4, 4, 8, 8}, .fill = kGreen}};
  const Snapshot image = renderer.Draw(frame);
  CheckPixel(image, 1, 1, kRedPixel);
  CheckPixel(image, 8, 8, kGreenPixel);
}

TEST_CASE("the scale maps logical to physical pixels") {
  const ValidatedRenderer renderer;
  Frame frame = MakeFrame(40, 40, kWhite, {{.rect = {8, 8, 16, 16}, .fill = kRed}});
  frame.scale = 1.25F;
  const Snapshot image = renderer.Draw(frame);
  CheckPixel(image, 9, 20, kWhitePixel);
  CheckPixel(image, 10, 20, kRedPixel);
  CheckPixel(image, 29, 20, kRedPixel);
  CheckPixel(image, 30, 20, kWhitePixel);
}

TEST_CASE("any number of rectangles is drawn") {
  const ValidatedRenderer renderer;
  // Grows the instance buffer twice, then draws into the larger one again.
  for (const uint32_t count : {3U, 100U, 1000U, 2U}) {
    CAPTURE(count);
    std::vector<RoundedRect> rects;
    rects.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
      const auto [x, y] = Cell(i);
      rects.push_back({.rect = {static_cast<float>(x), static_cast<float>(y), 3, 3}, .fill = kRed});
    }
    const Snapshot image = renderer.Draw(MakeFrame(200, 80, kWhite, std::move(rects)));
    for (uint32_t i = 0; i < count; ++i) {
      const auto [x, y] = Cell(i);
      CheckPixel(image, x + 1, y + 1, kRedPixel);
    }
    CheckPixel(image, 199, 79, kWhitePixel);
  }
}

TEST_CASE("one renderer draws frames of different sizes") {
  const ValidatedRenderer renderer;
  for (const PixelSize size : {PixelSize{16, 16}, {640, 480}, {1, 1}, {33, 7}}) {
    CAPTURE(size.width);
    // The second rectangle is outside of every frame.
    const Snapshot image = renderer.Draw(MakeFrame(
      size.width, size.height, kWhite,
      {{.rect = {0, 0, 1000, 1000}, .fill = kRed}, {.rect = {-20, -20, 10, 10}, .fill = kBlue}}));
    CheckPixel(image, 0, 0, kRedPixel);
    CheckPixel(image, size.width - 1, size.height - 1, kRedPixel);
  }
}

TEST_CASE("what cannot be drawn is an error") {
  const ValidatedRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  CHECK_FALSE(renderer.get()->DrawToImage(MakeFrame(0, 8, kWhite, {})).has_value());
  CHECK_FALSE(renderer.get()->DrawToImage(MakeFrame(8, 1U << 30U, kWhite, {})).has_value());
  CHECK_FALSE(renderer.get()->CreateTarget({}).has_value());
}

// Without this, a layer that reports nothing at all would look like a clean run.
TEST_CASE("validation messages reach the callback") {
  PrepareEnvironment();
  // The layer warns when its old and new settings are mixed, and the sync check is a new one.
  setenv("VK_LAYER_ENABLES", "VK_VALIDATION_FEATURE_ENABLE_BEST_PRACTICES_EXT", 1);
  int messages = 0;
  auto renderer = CreateVulkanRenderer({
    .validation = true,
    .on_validation_message = [&messages](std::string_view) { ++messages; },
  });
  unsetenv("VK_LAYER_ENABLES");
  CHECK(renderer.has_value());
  CHECK(messages > 0);
}

TEST_CASE("a line thinner than a pixel is faint, not half a pixel wide") {
  const ValidatedRenderer renderer;
  // 0.2 pixels wide, centred on the column of pixels at x = 4.
  const Snapshot image = renderer.Draw(
    MakeFrame(9, 9, Color{.alpha = 1},
              {{.rect = {.x = 4.4F, .y = 0, .width = 0.2F, .height = 9}, .fill = {1, 1, 1, 1}}}));
  CheckPixel(image, 4, 4, {51, 51, 51, 255});
}

std::shared_ptr<const Bitmap> Mask(PixelSize size, std::vector<uint8_t> coverage) {
  return std::make_shared<const Bitmap>(size, BitmapFormat::kMask, std::move(coverage));
}

// A color bitmap of premultiplied pixels, row by row.
std::shared_ptr<const Bitmap> Image(PixelSize size, const std::vector<Pixel>& pixels) {
  std::vector<uint8_t> bytes;
  bytes.reserve(pixels.size() * 4);
  for (const Pixel& pixel : pixels) {
    for (const int channel : pixel) {
      bytes.push_back(static_cast<uint8_t>(channel));
    }
  }
  return std::make_shared<const Bitmap>(size, BitmapFormat::kRgba, std::move(bytes));
}

std::shared_ptr<const Bitmap> Solid(PixelSize size, const Pixel& pixel) {
  return Image(size, std::vector<Pixel>(std::size_t{size.width} * size.height, pixel));
}

// Glyph ids of the fixed fonts.
constexpr uint32_t kDejaVuM = 48;
constexpr uint32_t kDejaVuA = 68;
constexpr uint32_t kEmojiGrinning = 883;

// One glyph at `origin` on the baseline.
GlyphRun Run(const std::shared_ptr<const FontFace>& font, uint32_t glyph, float size, Point origin,
             const Color& color = kWhite) {
  return {.font = font, .size = size, .origin = origin, .color = color, .glyphs = {{.id = glyph}}};
}

Frame TextFrame(std::vector<FrameItem> items, const Color& background = kClear, uint32_t width = 64,
                uint32_t height = 64) {
  return {.pixel_size = {width, height}, .background = background, .items = std::move(items)};
}

// The pixels that differ from the top left one, which the tests leave to the background.
struct Ink {
  uint32_t count = 0;
  uint32_t left = UINT32_MAX;
  uint32_t top = UINT32_MAX;
  uint32_t right = 0;
  uint32_t bottom = 0;
  int strongest_alpha = 0;
};

Ink FindInk(const Snapshot& image) {
  const Pixel background = At(image, 0, 0);
  Ink ink;
  for (uint32_t y = 0; y < image.size.height; ++y) {
    for (uint32_t x = 0; x < image.size.width; ++x) {
      const Pixel pixel = At(image, x, y);
      if (pixel != background) {
        ++ink.count;
        ink.left = std::min(ink.left, x);
        ink.top = std::min(ink.top, y);
        ink.right = std::max(ink.right, x);
        ink.bottom = std::max(ink.bottom, y);
        ink.strongest_alpha = std::max(ink.strongest_alpha, pixel.at(3));
      }
    }
  }
  return ink;
}

TEST_CASE("a letter is covered in the run's color") {
  const ValidatedRenderer renderer;
  const auto font = LoadTestFont("DejaVuSans.ttf");
  const Snapshot image = renderer.Draw(TextFrame({Run(font, kDejaVuM, 40, {8, 48}, kRed)}));
  const Ink ink = FindInk(image);
  // An M of 40 pixels sits on the baseline and is about 29 pixels high and 28 wide.
  CHECK(ink.left >= 9);
  CHECK(ink.right <= 45);
  CHECK(ink.top >= 17);
  CHECK(ink.top <= 20);
  CHECK(ink.bottom == 47);
  CHECK(ink.count > 250);
  CHECK(ink.strongest_alpha == 255);
  // The left stem.
  CheckPixel(image, ink.left + 1, 40, kRedPixel);
  // Coverage is premultiplied: no other color and no more color than alpha.
  for (uint32_t x = 0; x < 64; ++x) {
    const Pixel pixel = At(image, x, 30);
    CHECK(pixel.at(1) == 0);
    CHECK(std::abs(pixel.at(0) - pixel.at(3)) <= 1);
  }
}

TEST_CASE("text is blended with its alpha") {
  const ValidatedRenderer renderer;
  const auto font = LoadTestFont("DejaVuSans.ttf");
  const Snapshot image =
    renderer.Draw(TextFrame({Run(font, kDejaVuM, 40, {8, 48}, {1, 0, 0, 0.5F})}));
  const Ink ink = FindInk(image);
  CHECK(ink.strongest_alpha >= 127);
  CHECK(ink.strongest_alpha <= 129);
  CheckPixel(image, ink.left + 1, 40, {128, 0, 0, 128});
}

TEST_CASE("boxes cover text and text covers boxes") {
  const ValidatedRenderer renderer;
  const auto font = LoadTestFont("DejaVuSans.ttf");
  const Snapshot image = renderer.Draw(TextFrame({
    RoundedRect{.rect = {0, 0, 64, 64}, .fill = kRed},
    Run(font, kDejaVuM, 40, {8, 48}),
    RoundedRect{.rect = {0, 36, 64, 28}, .fill = kGreen},
  }));
  CheckPixel(image, 2, 2, kRedPixel);
  CheckPixel(image, 12, 25, kWhitePixel);
  CheckPixel(image, 12, 40, kGreenPixel);
}

TEST_CASE("an emoji keeps its colors and takes the run's alpha") {
  const ValidatedRenderer renderer;
  const auto font = LoadTestFont("NotoColorEmoji.ttf");
  const Snapshot image = renderer.Draw(TextFrame({Run(font, kEmojiGrinning, 40, {8, 44}, kBlue)}));
  const Pixel face = At(image, 33, 20);
  CHECK(face.at(0) > 200);
  CHECK(face.at(1) > 120);
  CHECK(face.at(2) < 120);
  CHECK(face.at(3) == 255);
  CheckPixel(image, 0, 0, {0, 0, 0, 0});
  const Snapshot faded =
    renderer.Draw(TextFrame({Run(font, kEmojiGrinning, 40, {8, 44}, {0, 0, 1, 0.5F})}));
  const Pixel half = At(faded, 33, 20);
  for (std::size_t channel = 0; channel < 4; ++channel) {
    CHECK(std::abs(half.at(channel) - (face.at(channel) / 2)) <= 1);
  }
  // The coverage image is not made for color glyphs.
  CHECK(GetAtlasStats(*renderer.get()).coverage_side == 0);
}

TEST_CASE("glyphs are drawn at the physical size") {
  const ValidatedRenderer renderer;
  const auto font = LoadTestFont("DejaVuSans.ttf");
  Frame scaled = TextFrame({Run(font, kDejaVuM, 32, {8, 40})});
  scaled.scale = 1.25F;
  const Snapshot image = renderer.Draw(scaled);
  CHECK((image.rgba == renderer.Draw(TextFrame({Run(font, kDejaVuM, 40, {10, 50})})).rgba));
}

TEST_CASE("x is placed to a quarter of a pixel and the baseline to a whole one") {
  const ValidatedRenderer renderer;
  const auto font = LoadTestFont("DejaVuSans.ttf");
  const auto draw = [&](Point origin) {
    return renderer.Draw(TextFrame({Run(font, kDejaVuM, 20, origin)})).rgba;
  };
  const auto whole = draw({10, 40});
  CHECK((draw({10.1F, 40.4F}) == whole));
  CHECK((draw({10.25F, 40}) != whole));
  CHECK((draw({10, 41}) != whole));
  CHECK(GetAtlasStats(*renderer.get()).uploads == 2);
}

TEST_CASE("only new glyphs are uploaded, and only visible ones are rasterized") {
  const ValidatedRenderer renderer;
  const auto font = LoadTestFont("DejaVuSans.ttf");
  renderer.Draw(TextFrame({RoundedRect{.rect = {0, 0, 8, 8}, .fill = kRed}}));
  renderer.Draw(TextFrame({Run(font, kDejaVuM, 20, {500, 30}), Run(font, kDejaVuM, 20, {8, -90})}));
  CHECK(GetAtlasStats(*renderer.get()).coverage_side == 0);
  CHECK(GetAtlasStats(*renderer.get()).uploads == 0);

  const Frame frame =
    TextFrame({Run(font, kDejaVuM, 20, {8, 30}), Run(font, kDejaVuM, 20, {40, 30})});
  const Snapshot first = renderer.Draw(frame);
  CHECK(GetAtlasStats(*renderer.get()).uploads == 1);
  CHECK(GetAtlasStats(*renderer.get()).coverage_side == 512);
  CHECK(GetAtlasStats(*renderer.get()).color_side == 0);
  CHECK((renderer.Draw(frame).rgba == first.rgba));
  CHECK(GetAtlasStats(*renderer.get()).uploads == 1);
  // A second glyph goes next to the first, which stays.
  const Snapshot both =
    renderer.Draw(TextFrame({Run(font, kDejaVuM, 20, {8, 30}), Run(font, kDejaVuA, 20, {40, 30})}));
  CHECK(GetAtlasStats(*renderer.get()).uploads == 2);
  CHECK(At(both, 10, 25) == At(first, 10, 25));
}

TEST_CASE("a full atlas grows, and at its largest is emptied") {
  const ValidatedRenderer renderer;
  const auto font = LoadTestFont("DejaVuSans.ttf");
  const Frame small = TextFrame({Run(font, kDejaVuM, 20, {8, 30})});
  const Snapshot before = renderer.Draw(small);
  // Each frame needs ten large glyphs of its own, about an eighth of the largest atlas.
  for (int frame = 0; frame < 12; ++frame) {
    CAPTURE(frame);
    std::vector<FrameItem> items;
    items.reserve(10);
    for (int i = 0; i < 10; ++i) {
      items.emplace_back(Run(font, kDejaVuM, static_cast<float>(600 + (frame * 10) + i), {0, 400}));
    }
    // Every glyph covers this pixel with its left stem.
    CheckPixel(renderer.Draw(TextFrame(std::move(items), kClear, 128)), 100, 32, kWhitePixel);
  }
  const AtlasStats stats = GetAtlasStats(*renderer.get());
  CHECK(stats.coverage_side == 4096);
  CHECK(stats.replacements > 3);
  CHECK(stats.dropped == 0);
  CHECK((renderer.Draw(small).rgba == before.rgba));
}

TEST_CASE("a frame that needs more than the atlas draws what fits") {
  const ValidatedRenderer renderer;
  const auto font = LoadTestFont("DejaVuSans.ttf");
  std::vector<FrameItem> items;
  items.reserve(60);
  for (int i = 0; i < 60; ++i) {
    items.emplace_back(Run(font, kDejaVuM, static_cast<float>(800 + i), {0, 400}));
  }
  const Frame frame = TextFrame(std::move(items), kClear, 128);
  CheckPixel(renderer.Draw(frame), 100, 32, kWhitePixel);
  CHECK(GetAtlasStats(*renderer.get()).dropped > 0);
  CheckPixel(renderer.Draw(frame), 100, 32, kWhitePixel);
  // Once, for many glyphs in two frames.
  CHECK(renderer.get()->TakeWarnings().size() == 1);
}

TEST_CASE("a font that cannot be drawn leaves out only its glyphs") {
  const ValidatedRenderer renderer;
  static constexpr std::array<std::byte, 64> kGarbage{};
  const auto broken = FontFace::Create(kGarbage, {}, {.name = "garbage"});
  const auto font = LoadTestFont("DejaVuSans.ttf");
  const Frame frame =
    TextFrame({Run(broken, 1, 20, {8, 30}), GlyphRun{}, Run(font, kDejaVuM, 2000, {8, 30}),
               Run(font, kDejaVuM, 40, {8, 48})});
  for (int i = 0; i < 2; ++i) {
    CHECK(FindInk(renderer.Draw(frame)).count > 250);
    CHECK(GetAtlasStats(*renderer.get()).failures == 2);
  }
  const std::vector<Error> warnings = renderer.get()->TakeWarnings();
  REQUIRE(warnings.size() == 2);
  CHECK(warnings[0].message.starts_with("font 'garbage': cannot open"));
  CHECK(warnings[1].message.ends_with("the glyph is too large"));
  CHECK(renderer.get()->TakeWarnings().empty());
}

// Whether the pixels of `clipped` are those of `whole` inside the given edges, and clear outside.
bool IsCut(const Snapshot& clipped, const Snapshot& whole, uint32_t left, uint32_t top,
           uint32_t right, uint32_t bottom) {
  for (uint32_t y = 0; y < whole.size.height; ++y) {
    for (uint32_t x = 0; x < whole.size.width; ++x) {
      const bool inside = x >= left && x < right && y >= top && y < bottom;
      if (At(clipped, x, y) != (inside ? At(whole, x, y) : Pixel{})) {
        return false;
      }
    }
  }
  return true;
}

TEST_CASE("a clip cuts rectangles and glyphs at whole physical pixels") {
  const ValidatedRenderer renderer;
  const auto font = LoadTestFont("DejaVuSans.ttf");
  const std::vector<FrameItem> content = {
    RoundedRect{.rect = {0, 0, 24, 48}, .fill = kRed},
    Run(font, kDejaVuM, 32, {16, 40}),
  };
  for (const float scale : {1.0F, 1.25F}) {
    CAPTURE(scale);
    Frame frame = TextFrame(content);
    frame.scale = scale;
    const Snapshot whole = renderer.Draw(frame);
    frame.items.insert(frame.items.begin(), SetClip{Rect{10, 18, 16, 14}});
    // At 1.25 the edges 12.5, 22.5, 32.5 and 40 round to the nearest pixel, halves up.
    const Snapshot clipped = renderer.Draw(frame);
    if (scale == 1) {
      CHECK(IsCut(clipped, whole, 10, 18, 26, 32));
    } else {
      CHECK(IsCut(clipped, whole, 13, 23, 33, 40));
    }
    CHECK(FindInk(clipped).count > 100);
  }
}

TEST_CASE("clips that share an edge neither overlap nor leave a gap") {
  const ValidatedRenderer renderer;
  Frame frame = TextFrame({}, kClear, 32, 8);
  frame.scale = 1.25F;
  const RoundedRect cover{.rect = {0, 0, 32, 8}, .fill = {1, 0, 0, 0.5F}};
  // The shared edge is at 12.875 physical pixels.
  frame.items = {SetClip{Rect{0, 0, 10.3F, 8}}, cover, SetClip{Rect{10.3F, 0, 10, 8}}, cover};
  const Snapshot image = renderer.Draw(frame);
  for (uint32_t x = 0; x < 25; ++x) {
    CheckPixel(image, x, 4, {128, 0, 0, 128});
  }
  CheckPixel(image, 26, 4, {0, 0, 0, 0});
}

TEST_CASE("a clip replaces the one before it, and can end or be empty") {
  const ValidatedRenderer renderer;
  Frame frame = TextFrame({}, kClear, 32, 32);
  const RoundedRect cover{.rect = {0, 0, 32, 32}, .fill = kRed};
  const RoundedRect dot{.rect = {28, 28, 4, 4}, .fill = kGreen};
  frame.items = {
    SetClip{Rect{0, 0, 8, 8}}, cover, SetClip{Rect{16, 0, 8, 8}}, cover, SetClip{}, dot};
  const Snapshot image = renderer.Draw(frame);
  CheckPixel(image, 4, 4, kRedPixel);
  CheckPixel(image, 20, 4, kRedPixel);
  CheckPixel(image, 12, 4, {0, 0, 0, 0});
  CheckPixel(image, 4, 20, {0, 0, 0, 0});
  CheckPixel(image, 30, 30, kGreenPixel);

  constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
  constexpr float kInfinity = std::numeric_limits<float>::infinity();
  for (const Rect empty :
       {Rect{8, 8, 0, 8}, Rect{8, 8, -4, 8}, Rect{40, 0, 8, 8}, Rect{kNan, 0, 8, 8},
        Rect{0, 0, kNan, 8}, Rect{1e30F, 0, 1e30F, 8}, Rect{-kInfinity, 0, kInfinity, 8}}) {
    CAPTURE(empty.x);
    CAPTURE(empty.width);
    frame.items = {SetClip{empty}, cover};
    CHECK(FindInk(renderer.Draw(frame)).count == 0);
  }
  // Beyond the frame on every side, however far.
  for (const Rect all : {Rect{-8, -8, 64, 64}, Rect{-1e30F, -1e30F, kInfinity, kInfinity}}) {
    frame.items = {SetClip{all}, cover};
    const Snapshot beyond = renderer.Draw(frame);
    CheckPixel(beyond, 0, 0, kRedPixel);
    CheckPixel(beyond, 31, 31, kRedPixel);
  }
}

TEST_CASE("the clip starts over with a frame that is built again") {
  const ValidatedRenderer renderer;
  const auto font = LoadTestFont("DejaVuSans.ttf");
  // The glyph does not fit the new atlas, which grows and makes the list start over.
  const Snapshot image =
    renderer.Draw(TextFrame({RoundedRect{.rect = {0, 0, 8, 8}, .fill = kRed},
                             SetClip{Rect{32, 0, 96, 64}}, Run(font, kDejaVuM, 900, {0, 400})},
                            kClear, 128));
  CHECK(GetAtlasStats(*renderer.get()).replacements > 0);
  CheckPixel(image, 4, 4, kRedPixel);
  CheckPixel(image, 100, 32, kWhitePixel);
}

TEST_CASE("only what is drawn under another clip starts a batch") {
  PrepareEnvironment();
  auto device = Device::Create({});
  REQUIRE(device.has_value());
  GlyphAtlas atlas(**device);
  TextureCache textures(**device);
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
  CHECK(list.batches[1].scissor.extent.width == 4);
  CHECK(list.batches[2].scissor.extent.width == 64);
}

// A white stroke on black, so that a pixel's red is its coverage.
Snapshot DrawStroke(const ValidatedRenderer& renderer, const Stroke& stroke, float scale = 1) {
  Frame frame = TextFrame({stroke}, Color{.alpha = 1}, 32, 32);
  frame.scale = scale;
  return renderer.Draw(frame);
}

Pixel Gray(int value) { return {value, value, value, 255}; }

TEST_CASE("a stroke is a line with round ends, antialiased over a pixel") {
  const ValidatedRenderer renderer;
  // 4 pixels wide around y = 16, from x = 8 to 24.
  const Snapshot flat = DrawStroke(renderer, {{8, 16}, {24, 16}, 4, kWhite});
  CheckPixel(flat, 16, 14, kWhitePixel);
  CheckPixel(flat, 16, 17, kWhitePixel);
  CheckPixel(flat, 16, 13, Gray(0));
  CheckPixel(flat, 16, 18, Gray(0));
  // The round end reaches 2 past x = 8, and leaves the corner of its square out.
  CheckPixel(flat, 6, 15, Gray(234));
  CheckPixel(flat, 6, 14, Gray(97));
  CheckPixel(flat, 5, 15, Gray(0));
  CheckPixel(flat, 25, 16, Gray(234));
  CheckPixel(flat, 26, 16, Gray(0));

  const Snapshot upright = DrawStroke(renderer, {{16, 8}, {16, 24}, 4, kWhite});
  CheckPixel(upright, 14, 16, kWhitePixel);
  CheckPixel(upright, 17, 16, kWhitePixel);
  CheckPixel(upright, 13, 16, Gray(0));
  CheckPixel(upright, 18, 16, Gray(0));
  CheckPixel(upright, 15, 6, Gray(234));

  // An edge through the middle of a pixel covers half of it.
  const Snapshot half = DrawStroke(renderer, {{8, 16.5F}, {24, 16.5F}, 4, kWhite});
  CheckPixel(half, 16, 14, Gray(128));
  CheckPixel(half, 16, 15, kWhitePixel);
  CheckPixel(half, 16, 18, Gray(128));
}

TEST_CASE("a diagonal stroke follows its line, in either direction") {
  const ValidatedRenderer renderer;
  const Snapshot image = DrawStroke(renderer, {{4, 4}, {28, 28}, 4, kWhite});
  for (const uint32_t i : {5U, 16U, 26U}) {
    CheckPixel(image, i, i, kWhitePixel);
    CheckPixel(image, i + 4, i - 4, Gray(0));
  }
  CheckPixel(image, 1, 1, Gray(0));
  CheckPixel(image, 30, 30, Gray(0));
  // The centre of this pixel is 1.41 from the line, so 0.59 inside it.
  CheckPixel(image, 17, 15, kWhitePixel);
  // 2.12 from the line: just outside, where only the antialiasing reaches.
  CheckPixel(image, 18, 15, Gray(97));
  const Snapshot back = DrawStroke(renderer, {{28, 28}, {4, 4}, 4, kWhite});
  CHECK((back.rgba == image.rgba));
}

TEST_CASE("a stroke without a length is a dot, and one without a width is nothing") {
  const ValidatedRenderer renderer;
  const Snapshot dot = DrawStroke(renderer, {{16, 16}, {16, 16}, 8, kWhite});
  const Ink ink = FindInk(dot);
  CHECK(ink.left == 12);
  CHECK(ink.right == 19);
  CHECK(ink.top == 12);
  CHECK(ink.bottom == 19);
  CheckPixel(dot, 16, 16, kWhitePixel);
  CheckPixel(dot, 12, 12, Gray(0));

  constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
  for (const float width : {0.0F, -4.0F, kNan}) {
    CHECK(FindInk(DrawStroke(renderer, {{4, 16}, {28, 16}, width, kWhite})).count == 0);
  }
}

TEST_CASE("a stroke thinner than a pixel is faint") {
  const ValidatedRenderer renderer;
  const Snapshot image = DrawStroke(renderer, {{4, 16.5F}, {28, 16.5F}, 0.2F, kWhite});
  CheckPixel(image, 16, 16, Gray(51));
  CheckPixel(image, 16, 15, Gray(0));
  CheckPixel(image, 16, 17, Gray(0));
}

TEST_CASE("a stroke is scaled, and antialiased over one physical pixel") {
  const ValidatedRenderer renderer;
  // At 1.25 it is 5 pixels wide around y = 20, from x = 10 to 30.
  const Snapshot image = DrawStroke(renderer, {{8, 16}, {24, 16}, 4, kWhite}, 1.25F);
  CheckPixel(image, 20, 16, Gray(0));
  CheckPixel(image, 20, 17, Gray(128));
  CheckPixel(image, 20, 18, kWhitePixel);
  CheckPixel(image, 20, 21, kWhitePixel);
  CheckPixel(image, 20, 22, Gray(128));
  CheckPixel(image, 20, 23, Gray(0));
  CHECK(FindInk(image).left == 7);
}

TEST_CASE("strokes keep their order between rectangles") {
  const ValidatedRenderer renderer;
  const Snapshot image = renderer.Draw(TextFrame({
    RoundedRect{.rect = {0, 0, 32, 32}, .fill = kRed},
    Stroke{{0, 16}, {32, 16}, 8, kWhite},
    RoundedRect{.rect = {12, 0, 8, 32}, .fill = kGreen},
    Stroke{{16, 0}, {16, 8}, 4, {0, 0, 1, 0.5F}},
  }));
  CheckPixel(image, 4, 4, kRedPixel);
  CheckPixel(image, 4, 16, kWhitePixel);
  CheckPixel(image, 13, 16, kGreenPixel);
  CheckPixel(image, 16, 4, {0, 127, 128, 255});
}

TEST_CASE("a clip cuts strokes, and what is outside it is not drawn") {
  const ValidatedRenderer renderer;
  const Stroke stroke{{4, 4}, {28, 28}, 6, kRed};
  const Snapshot whole = renderer.Draw(TextFrame({stroke}));
  const Snapshot clipped = renderer.Draw(TextFrame({SetClip{Rect{10, 8, 12, 16}}, stroke}));
  CHECK(IsCut(clipped, whole, 10, 8, 22, 24));
  CHECK(FindInk(clipped).count > 20);

  PrepareEnvironment();
  auto device = Device::Create({});
  REQUIRE(device.has_value());
  GlyphAtlas atlas(**device);
  TextureCache textures(**device);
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

TEST_CASE("a picture of its own size is drawn pixel for pixel") {
  const ValidatedRenderer renderer;
  // Every pixel differs from its neighbours, some are translucent.
  std::vector<Pixel> pixels;
  for (int y = 0; y < 5; ++y) {
    for (int x = 0; x < 7; ++x) {
      const int alpha = (x + y) % 2 == 0 ? 255 : 128;
      pixels.push_back({x * 18, y * 25, (x * y * 5) % 128, alpha});
    }
  }
  const auto bitmap = Image({7, 5}, pixels);
  for (const float scale : {1.0F, 1.25F, 1.75F}) {
    CAPTURE(scale);
    Frame frame =
      TextFrame({Picture{.bitmap = bitmap, .rect = {10 / scale, 9 / scale, 7 / scale, 5 / scale}}});
    frame.scale = scale;
    const Snapshot image = renderer.Draw(frame);
    for (uint32_t y = 0; y < 5; ++y) {
      for (uint32_t x = 0; x < 7; ++x) {
        CAPTURE(x);
        CAPTURE(y);
        CHECK((At(image, 10 + x, 9 + y) == pixels.at((y * 7) + x)));
      }
    }
    const Ink ink = FindInk(image);
    CHECK(ink.left >= 10);
    CHECK(ink.right == 16);
    CHECK(ink.top == 9);
    CHECK(ink.bottom == 13);
  }
  const TextureStats stats = GetTextureStats(*renderer.get());
  CHECK(stats.textures == 1);
  CHECK(stats.uploads == 1);
  // Color pictures do not go to the atlas.
  CHECK(GetAtlasStats(*renderer.get()).coverage_side == 0);
  CHECK(GetAtlasStats(*renderer.get()).color_side == 0);
}

TEST_CASE("a picture is blended as premultiplied, and takes only the color's alpha") {
  const ValidatedRenderer renderer;
  const auto bitmap = Solid({4, 4}, {100, 0, 0, 128});
  const Snapshot image = renderer.Draw(
    TextFrame({Picture{.bitmap = bitmap, .rect = {0, 0, 4, 4}},
               Picture{.bitmap = bitmap, .rect = {8, 0, 4, 4}, .color = {0, 1, 0, 0.5F}},
               Picture{.bitmap = bitmap, .rect = {16, 0, 4, 4}, .color = {0, 0, 0, 0}},
               Picture{.rect = {24, 0, 4, 4}}},
              kWhite));
  CheckPixel(image, 1, 1, {227, 127, 127, 255});
  CheckPixel(image, 9, 1, {241, 191, 191, 255});
  CheckPixel(image, 17, 1, kWhitePixel);
  CheckPixel(image, 25, 1, kWhitePixel);
}

TEST_CASE("a mask of its own size is drawn from the atlas, in the color") {
  const ValidatedRenderer renderer;
  const std::vector<uint8_t> coverage = {0, 64, 128, 255, 255, 128, 64, 0};
  const auto mask = Mask({4, 2}, coverage);
  for (const float scale : {1.0F, 1.25F}) {
    CAPTURE(scale);
    Frame frame = TextFrame(
      {Picture{.bitmap = mask, .rect = {4 / scale, 4 / scale, 4 / scale, 2 / scale}, .color = kRed},
       Picture{.bitmap = mask,
               .rect = {12 / scale, 4 / scale, 4 / scale, 2 / scale},
               .color = {0, 0, 1, 0.5F}}});
    frame.scale = scale;
    const Snapshot image = renderer.Draw(frame);
    for (uint32_t i = 0; i < coverage.size(); ++i) {
      const int value = coverage.at(i);
      CheckPixel(image, 4 + (i % 4), 4 + (i / 4), {value, 0, 0, value});
      CheckPixel(image, 12 + (i % 4), 4 + (i / 4), {0, 0, value / 2, value / 2});
    }
  }
  CHECK(GetAtlasStats(*renderer.get()).uploads == 1);
  CHECK(GetAtlasStats(*renderer.get()).coverage_side == 512);
  CHECK(GetTextureStats(*renderer.get()).textures == 0);
}

TEST_CASE("a mask of another size, or a large one, has a texture of its own") {
  const ValidatedRenderer renderer;
  const auto small = Mask({2, 2}, std::vector<uint8_t>(4, 255));
  const auto wide =
    Mask({kMaxGlyphSide + 1, 2}, std::vector<uint8_t>(2 * (kMaxGlyphSide + 1), 128));
  const Snapshot image = renderer.Draw(
    TextFrame({Picture{.bitmap = small, .rect = {4, 4, 8, 8}, .color = {1, 0, 0, 0.5F}},
               Picture{.bitmap = wide, .rect = {0, 20, kMaxGlyphSide + 1, 2}, .color = kGreen}}));
  CheckPixel(image, 4, 4, {128, 0, 0, 128});
  CheckPixel(image, 11, 11, {128, 0, 0, 128});
  CheckPixel(image, 12, 11, {0, 0, 0, 0});
  CheckPixel(image, 30, 21, {0, 128, 0, 128});
  CHECK(GetTextureStats(*renderer.get()).textures == 2);
  CHECK(GetAtlasStats(*renderer.get()).coverage_side == 0);
}

TEST_CASE("a picture is stretched smoothly, without what is past its edges") {
  const ValidatedRenderer renderer;
  const auto up = Image({2, 1}, {{0, 0, 0, 255}, {255, 255, 255, 255}});
  // A checkerboard, whose pixels average to gray at half the size.
  std::vector<Pixel> board;
  board.reserve(16);
  for (int i = 0; i < 16; ++i) {
    board.push_back(((i % 4) + (i / 4)) % 2 == 0 ? kWhitePixel : Pixel{0, 0, 0, 255});
  }
  const auto down = Image({4, 4}, board);
  const Snapshot image = renderer.Draw(TextFrame(
    {Picture{.bitmap = up, .rect = {0, 0, 8, 8}}, Picture{.bitmap = down, .rect = {16, 0, 2, 2}}}));
  const std::array<int, 8> expected = {0, 0, 32, 96, 159, 223, 255, 255};
  for (uint32_t x = 0; x < expected.size(); ++x) {
    const int value = expected.at(x);
    CheckPixel(image, x, 0, {value, value, value, 255});
    CheckPixel(image, x, 7, {value, value, value, 255});
  }
  CheckPixel(image, 16, 0, Gray(128));
  CheckPixel(image, 17, 1, Gray(128));
  CheckPixel(image, 18, 0, {0, 0, 0, 0});
}

TEST_CASE("a clip cuts pictures, and those outside it are not uploaded") {
  const ValidatedRenderer renderer;
  const auto picture = Solid({24, 24}, kRedPixel);
  const auto mask = Mask({16, 16}, std::vector<uint8_t>(256, 255));
  for (const float scale : {1.0F, 1.25F}) {
    CAPTURE(scale);
    Frame frame = TextFrame({Picture{.bitmap = picture, .rect = {0, 0, 24 / scale, 24 / scale}},
                             Picture{.bitmap = mask,
                                     .rect = {24 / scale, 16 / scale, 16 / scale, 16 / scale},
                                     .color = kGreen}});
    frame.scale = scale;
    const Snapshot whole = renderer.Draw(frame);
    frame.items.insert(frame.items.begin(),
                       SetClip{Rect{16 / scale, 8 / scale, 16 / scale, 16 / scale}});
    const Snapshot clipped = renderer.Draw(frame);
    CHECK(IsCut(clipped, whole, 16, 8, 32, 24));
    CHECK(FindInk(clipped).count > 100);
  }

  const auto hidden = Solid({4, 4}, kRedPixel);
  const auto hidden_mask = Mask({4, 4}, std::vector<uint8_t>(16, 255));
  const uint64_t uploads = GetAtlasStats(*renderer.get()).uploads;
  renderer.Draw(
    TextFrame({Picture{.bitmap = hidden, .rect = {64, 0, 4, 4}},
               Picture{.bitmap = hidden_mask, .rect = {-4, 0, 4, 4}}, SetClip{Rect{8, 8, 8, 8}},
               Picture{.bitmap = hidden, .rect = {20, 20, 4, 4}},
               Picture{.bitmap = hidden_mask, .rect = {20, 20, 4, 4}}, SetClip{Rect{}},
               Picture{.bitmap = hidden, .rect = {0, 0, 4, 4}}}));
  CHECK(GetTextureStats(*renderer.get()).uploads == 1);
  CHECK(GetAtlasStats(*renderer.get()).uploads == uploads);
}

TEST_CASE("a picture is cut at the round corners of its clip, smoothly") {
  const ValidatedRenderer renderer;
  const auto red = Solid({8, 8}, kRedPixel);
  for (const float scale : {1.0F, 1.25F}) {
    CAPTURE(scale);
    // The clip is 40x30 pixels at (10, 10) with a radius of 10. The picture reaches past it, as
    // one that covers its bounds does.
    const RoundedClip clip{.rect = {10 / scale, 10 / scale, 40 / scale, 30 / scale},
                           .radius = 10 / scale};
    Frame frame = TextFrame(
      {Picture{.bitmap = red, .rect = {0, 0, 64 / scale, 48 / scale}, .clip = clip}}, kWhite);
    frame.scale = scale;
    const Snapshot image = renderer.Draw(frame);
    CheckPixel(image, 30, 25, kRedPixel);
    CheckPixel(image, 30, 10, kRedPixel);
    CheckPixel(image, 10, 25, kRedPixel);
    CheckPixel(image, 49, 25, kRedPixel);
    CheckPixel(image, 30, 39, kRedPixel);
    CheckPixel(image, 30, 9, kWhitePixel);
    CheckPixel(image, 9, 25, kWhitePixel);
    CheckPixel(image, 50, 25, kWhitePixel);
    CheckPixel(image, 10, 10, kWhitePixel);
    CheckPixel(image, 49, 39, kWhitePixel);
    const Pixel edge = At(image, 12, 13);
    CHECK(edge.at(1) > 20);
    CHECK(edge.at(1) < 235);

    // The same outline as a rectangle's.
    const Snapshot rect = renderer.Draw([&] {
      Frame outline =
        TextFrame({RoundedRect{.rect = clip.rect, .radius = clip.radius, .fill = kRed}}, kWhite);
      outline.scale = scale;
      return outline;
    }());
    for (uint32_t y = 10; y < 20; ++y) {
      for (uint32_t x = 10; x < 20; ++x) {
        CheckPixel(image, x, y, At(rect, x, y));
      }
    }
  }
}

TEST_CASE("the radius of a picture's clip is at most half of its shorter side") {
  const ValidatedRenderer renderer;
  const Snapshot image = renderer.Draw(TextFrame(
    {Picture{.bitmap = Solid({8, 8}, kRedPixel),
             .rect = {4, 4, 40, 20},
             .clip = {.rect = {4, 4, 40, 20}, .radius = 1000}},
     Picture{.bitmap = Solid({8, 8}, kRedPixel), .rect = {0, 40, 4, 4}, .clip = {.radius = 4}}},
    kWhite));
  CheckPixel(image, 24, 4, kRedPixel);
  CheckPixel(image, 5, 14, kRedPixel);
  CheckPixel(image, 5, 5, kWhitePixel);
  CheckPixel(image, 1, 41, kWhitePixel);
}

TEST_CASE("a mask with round corners has a texture, also at its own size") {
  const ValidatedRenderer renderer;
  const auto mask = Mask({16, 16}, std::vector<uint8_t>(256, 255));
  const Snapshot image = renderer.Draw(TextFrame({Picture{
    .bitmap = mask,
    .rect = {0, 0, 16, 16},
    .color = kRed,
    .clip = {.rect = {0, 0, 16, 16}, .radius = 8},
  }}));
  CheckPixel(image, 8, 8, kRedPixel);
  CheckPixel(image, 0, 0, {0, 0, 0, 0});
  CHECK(GetTextureStats(*renderer.get()).textures == 1);
  CHECK(GetAtlasStats(*renderer.get()).coverage_side == 0);
}

TEST_CASE("pictures keep their order among rectangles and text") {
  const ValidatedRenderer renderer;
  const auto font = LoadTestFont("DejaVuSans.ttf");
  const auto blue = Solid({64, 64}, {0, 0, 255, 255});
  const auto green = Solid({64, 14}, kGreenPixel);
  const Snapshot image = renderer.Draw(TextFrame({
    RoundedRect{.rect = {0, 0, 64, 64}, .fill = kRed},
    Picture{.bitmap = blue, .rect = {0, 4, 64, 64}},
    Run(font, kDejaVuM, 40, {8, 48}),
    Picture{.bitmap = green, .rect = {0, 36, 64, 14}},
    Picture{.bitmap = blue, .rect = {0, 40, 64, 64}},
    Picture{.bitmap = Mask({4, 4}, std::vector<uint8_t>(16, 255)),
            .rect = {0, 56, 4, 4},
            .color = kWhite},
    RoundedRect{.rect = {0, 60, 64, 4}, .fill = kRed},
  }));
  CheckPixel(image, 2, 2, kRedPixel);
  CheckPixel(image, 2, 10, {0, 0, 255, 255});
  CheckPixel(image, 12, 25, kWhitePixel);
  CheckPixel(image, 12, 38, kGreenPixel);
  CheckPixel(image, 12, 42, {0, 0, 255, 255});
  CheckPixel(image, 1, 57, kWhitePixel);
  CheckPixel(image, 1, 62, kRedPixel);
}

TEST_CASE("many pictures are drawn, and their textures go with their bitmaps") {
  const ValidatedRenderer renderer;
  for (int round = 0; round < 4; ++round) {
    CAPTURE(round);
    std::vector<FrameItem> items;
    for (uint32_t i = 0; i < 600; ++i) {
      const auto [x, y] = Cell(i);
      items.emplace_back(
        Picture{.bitmap = Solid({3, 3}, {static_cast<int>(i % 256), round * 60, 0, 255}),
                .rect = {static_cast<float>(x), static_cast<float>(y), 3, 3}});
    }
    // The frame holds the only references.
    const Snapshot image = renderer.Draw(TextFrame(std::move(items), kClear, 200, 80));
    for (uint32_t i = 0; i < 600; ++i) {
      const auto [x, y] = Cell(i);
      CheckPixel(image, x + 1, y + 1, {static_cast<int>(i % 256), round * 60, 0, 255});
    }
    CHECK(GetTextureStats(*renderer.get()).textures == 600);
  }
  renderer.Draw(TextFrame({}));
  CHECK(GetTextureStats(*renderer.get()).textures == 0);
  CHECK(GetTextureStats(*renderer.get()).uploads == 2400);
}

TEST_CASE("a texture is kept as long as its bitmap, drawn or not") {
  const ValidatedRenderer renderer;
  auto bitmap = Solid({4, 4}, kRedPixel);
  const auto frame = [&bitmap] {
    return TextFrame({Picture{.bitmap = bitmap, .rect = {0, 0, 4, 4}}});
  };
  renderer.Draw(frame());
  renderer.Draw(TextFrame({}));
  CHECK(GetTextureStats(*renderer.get()).textures == 1);
  CheckPixel(renderer.Draw(frame()), 1, 1, kRedPixel);
  CHECK(GetTextureStats(*renderer.get()).uploads == 1);
  {
    // Only a frame holds it now.
    const Frame last = frame();
    bitmap.reset();
    renderer.Draw(last);
    CHECK(GetTextureStats(*renderer.get()).textures == 1);
  }
  renderer.Draw(TextFrame({}));
  CHECK(GetTextureStats(*renderer.get()).textures == 0);
}

TEST_CASE("a picture too large for the device is left out") {
  const ValidatedRenderer renderer;
  // Larger than any device's largest image.
  const auto huge = Solid({70'000, 1}, kRedPixel);
  const Frame frame = TextFrame({Picture{.bitmap = huge, .rect = {0, 0, 64, 4}},
                                 RoundedRect{.rect = {0, 8, 8, 8}, .fill = kGreen}});
  for (int i = 1; i <= 2; ++i) {
    const Snapshot image = renderer.Draw(frame);
    CheckPixel(image, 1, 1, {0, 0, 0, 0});
    CheckPixel(image, 1, 9, kGreenPixel);
    CHECK(GetTextureStats(*renderer.get()).failures == i);
    CHECK(GetTextureStats(*renderer.get()).textures == 0);
    // Only the first time.
    CHECK(renderer.get()->TakeWarnings().size() == (i == 1 ? 1 : 0));
  }
  CheckPixel(renderer.Draw(TextFrame({Picture{.bitmap = Solid({0, 0}, {}), .rect = {0, 0, 4, 4}}})),
             1, 1, {0, 0, 0, 0});
}

// As when the swapchain is out of date between preparing a frame and drawing it.
TEST_CASE("the pictures of a frame that is prepared and dropped are uploaded later") {
  PrepareEnvironment();
  std::vector<std::string> messages;
  {
    auto device = Device::Create({
      .validation = true,
      .on_validation_message =
        [&messages](std::string_view message) { messages.emplace_back(message); },
    });
    REQUIRE(device.has_value());
    GlyphAtlas atlas(**device);
    TextureCache textures(**device);
    Pipelines pipelines((*device)->handle());
    auto dropped = FrameSlot::Create(**device, atlas, textures);
    auto drawn = FrameSlot::Create(**device, atlas, textures);
    REQUIRE(dropped.has_value());
    REQUIRE(drawn.has_value());

    auto gone = Solid({4, 4}, kRedPixel);
    const auto kept = Solid({4, 4}, kGreenPixel);
    const auto mask = Mask({4, 4}, std::vector<uint8_t>(16, 255));
    {
      const Frame frame = TextFrame({Picture{.bitmap = gone, .rect = {0, 0, 4, 4}},
                                     Picture{.bitmap = kept, .rect = {8, 0, 4, 4}},
                                     Picture{.bitmap = mask, .rect = {16, 0, 4, 4}}});
      REQUIRE(dropped->Prepare(frame).has_value());
    }
    gone.reset();
    CHECK(textures.stats().uploads == 0);
    const Frame frame = TextFrame({Picture{.bitmap = kept, .rect = {8, 0, 4, 4}},
                                   Picture{.bitmap = mask, .rect = {16, 0, 4, 4}, .color = kRed}});
    const auto image = DrawOffscreen(**device, *drawn, pipelines, frame);
    REQUIRE(image.has_value());
    CheckPixel(*image, 9, 1, kGreenPixel);
    CheckPixel(*image, 17, 1, kRedPixel);
    CHECK(textures.stats().textures == 1);
    CHECK(textures.stats().uploads == 1);
  }
  for (const std::string& message : messages) {
    FAIL_CHECK(message);
  }
}

// `DrawToImage` waits for the GPU, so this drives two slots by hand, as a window target does.
TEST_CASE("glyphs are uploaded and the atlas replaced while frames are in flight") {
  PrepareEnvironment();
  std::vector<std::string> messages;
  {
    auto device = Device::Create({
      .validation = true,
      .on_validation_message =
        [&messages](std::string_view message) { messages.emplace_back(message); },
    });
    REQUIRE(device.has_value());
    GlyphAtlas atlas(**device);
    TextureCache textures(**device);
    Pipelines pipelines((*device)->handle());

    constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_UNORM;
    constexpr VkExtent2D kExtent{64, 64};
    struct InFlight {
      FrameSlot slot;
      GpuImage image;
      UniqueImageView view;
    };
    std::vector<InFlight> in_flight;
    for (int i = 0; i < 2; ++i) {
      auto slot = FrameSlot::Create(**device, atlas, textures);
      auto image = GpuImage::Create((*device)->allocator(), kFormat, kExtent,
                                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
      REQUIRE(slot.has_value());
      REQUIRE(image.has_value());
      auto view = CreateColorView((*device)->handle(), image->handle(), kFormat);
      REQUIRE(view.has_value());
      in_flight.push_back({std::move(*slot), std::move(*image), std::move(*view)});
    }

    const auto font = LoadTestFont("DejaVuSans.ttf");
    const auto emoji = LoadTestFont("NotoColorEmoji.ttf");
    std::shared_ptr<const Bitmap> previous;
    for (int i = 0; i < 24; ++i) {
      // New glyphs in every frame: small ones that fit, and large ones that fill the atlas.
      const auto step = static_cast<float>(i);
      // A new picture too, while the one before it is still drawn by the frame in flight.
      auto picture = Solid({8, 8}, {255, 0, 0, 255});
      const Frame frame = TextFrame({
        Picture{.bitmap = picture, .rect = {40, 40, 8, 8}},
        Picture{.bitmap = previous ? previous : picture, .rect = {50, 40, 8, 8}},
        Picture{.bitmap = Mask({4, 4}, std::vector<uint8_t>(16, 255)), .rect = {0, 50, 4, 4}},
        Run(font, kDejaVuM, 10 + step, {0, 30}),
        Run(emoji, kEmojiGrinning, 20 + step, {20, 30}),
        Run(font, kDejaVuM, 700 + (8 * step), {0, 400}),
        Run(font, kDejaVuA, 900 + (4 * step), {0, 400}),
      });
      InFlight& current = in_flight[i % 2];
      REQUIRE((*device)->CollectGarbage().has_value());
      REQUIRE(current.slot.Prepare(frame).has_value());
      auto commands = current.slot.Begin();
      REQUIRE(commands.has_value());
      TransitionImage(
        *commands, current.image.handle(),
        {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
         VK_ACCESS_2_NONE},
        {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
         VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT});
      REQUIRE(
        current.slot.Render(pipelines, kFormat, current.view.get(), kExtent, Color{.alpha = 1})
          .has_value());
      REQUIRE(current.slot.Submit(VK_NULL_HANDLE, VK_NULL_HANDLE).has_value());
      previous = std::move(picture);
    }
    CHECK(textures.stats().uploads == 24);
    CHECK(textures.stats().textures <= 3);
    CHECK(atlas.stats().replacements > 2);
    CHECK(atlas.stats().coverage_side == 4096);
    REQUIRE((*device)->Wait((*device)->last_submitted()).has_value());
  }
  for (const std::string& message : messages) {
    FAIL_CHECK(message);
  }
}

}  // namespace
}  // namespace mimikit
