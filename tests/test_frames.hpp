#ifndef MIMIKIT_TESTS_TEST_FRAMES_HPP_
#define MIMIKIT_TESTS_TEST_FRAMES_HPP_

// What the tests of the renderers draw, and how they look at the result.

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/color.hpp"
#include "renderer/renderer.hpp"
#include "scene/bitmap.hpp"
#include "scene/frame.hpp"

namespace mimikit {

using Pixel = std::array<int, 4>;

inline constexpr Color kRed{1, 0, 0, 1};
inline constexpr Color kGreen{0, 1, 0, 1};
inline constexpr Color kBlue{0, 0, 1, 1};
inline constexpr Color kWhite{1, 1, 1, 1};
inline constexpr Color kClear{0, 0, 0, 0};
inline constexpr Pixel kRedPixel{255, 0, 0, 255};
inline constexpr Pixel kGreenPixel{0, 255, 0, 255};
inline constexpr Pixel kWhitePixel{255, 255, 255, 255};

inline Pixel At(const Snapshot& image, uint32_t x, uint32_t y) {
  const std::size_t offset = ((std::size_t{y} * image.size.width) + x) * 4;
  return {image.rgba.at(offset), image.rgba.at(offset + 1), image.rgba.at(offset + 2),
          image.rgba.at(offset + 3)};
}

// Allows for the GPU's rounding to 8 bits.
inline void CheckPixel(const Snapshot& image, uint32_t x, uint32_t y, const Pixel& expected) {
  const Pixel actual = At(image, x, y);
  CAPTURE(x);
  CAPTURE(y);
  for (std::size_t channel = 0; channel < expected.size(); ++channel) {
    CAPTURE(channel);
    CHECK(actual.at(channel) >= expected.at(channel) - 1);
    CHECK(actual.at(channel) <= expected.at(channel) + 1);
  }
}

inline Frame MakeFrame(uint32_t width, uint32_t height, const Color& background,
                       std::vector<RoundedRect> rects) {
  return {
    .pixel_size = {width, height}, .background = background, .items = {rects.begin(), rects.end()}};
}

inline std::shared_ptr<const Bitmap> Mask(PixelSize size, std::vector<uint8_t> coverage) {
  return std::make_shared<const Bitmap>(size, BitmapFormat::kMask, std::move(coverage));
}

// A color bitmap of premultiplied pixels, row by row.
inline std::shared_ptr<const Bitmap> Image(PixelSize size, const std::vector<Pixel>& pixels) {
  std::vector<uint8_t> bytes;
  bytes.reserve(pixels.size() * 4);
  for (const Pixel& pixel : pixels) {
    for (const int channel : pixel) {
      bytes.push_back(static_cast<uint8_t>(channel));
    }
  }
  return std::make_shared<const Bitmap>(size, BitmapFormat::kRgba, std::move(bytes));
}

inline std::shared_ptr<const Bitmap> Solid(PixelSize size, const Pixel& pixel) {
  return Image(size, std::vector<Pixel>(std::size_t{size.width} * size.height, pixel));
}

// Glyph ids of the fixed fonts.
inline constexpr uint32_t kDejaVuM = 48;
inline constexpr uint32_t kDejaVuA = 68;
inline constexpr uint32_t kEmojiGrinning = 883;

// One glyph at `origin` on the baseline.
inline GlyphRun Run(const std::shared_ptr<const FontFace>& font, uint32_t glyph, float size,
                    Point origin, const Color& color = kWhite) {
  return {.font = font, .size = size, .origin = origin, .color = color, .glyphs = {{.id = glyph}}};
}

inline Frame TextFrame(std::vector<FrameItem> items, const Color& background = kClear,
                       uint32_t width = 64, uint32_t height = 64) {
  return {.pixel_size = {width, height}, .background = background, .items = std::move(items)};
}

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_TEST_FRAMES_HPP_
