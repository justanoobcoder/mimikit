#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <vector>

#include <doctest/doctest.h>

#include "core/pixel_size.hpp"
#include "gif_builder.hpp"
#include "image/decoder.hpp"
#include "scene/bitmap.hpp"

namespace mimikit {
namespace {

using Bytes = std::vector<std::byte>;
using Pixels = std::vector<uint8_t>;

const GifPalette kColors(kGifColors.begin(), kGifColors.end());

Pixels Decode(const Bytes& data, const DecodeRequest& request = {}) {
  const auto decoded = DecodeImage(data, request);
  REQUIRE_MESSAGE(decoded.has_value(), decoded.error().message);
  return {decoded->bitmap->pixels().begin(), decoded->bitmap->pixels().end()};
}

std::string Failure(const Bytes& data) {
  const auto decoded = DecodeImage(data, {});
  REQUIRE_FALSE(decoded.has_value());
  return decoded.error().message;
}

// One image of the whole screen.
GifFile Simple(int width, int height, std::vector<uint8_t> indices) {
  return {.width = width,
          .height = height,
          .palette = kColors,
          .images = {{.width = width, .height = height, .indices = std::move(indices)}}};
}

// A screen of `width` x 1 whose image data is these codes.
Bytes FromCodes(int width, const std::vector<std::pair<int, int>>& codes, int min_code_size = 2) {
  GifFile file = Simple(width, 1, {});
  file.images[0].data = {min_code_size, PackCodes(codes)};
  return MakeGif(file);
}

TEST_CASE("a GIF of either version is decoded") {
  for (const char version : {'7', '9'}) {
    GifFile file = Simple(2, 2, {0, 1, 2, 3});
    file.version = version;
    const Bytes gif = MakeGif(file);
    CHECK(Decode(gif) == GifPixels("rgbw"));
    const auto decoded = DecodeImage(gif, {});
    CHECK(decoded->natural_size == PixelSize{2, 2});
    CHECK_FALSE(decoded->scalable);
  }
}

TEST_CASE("a GIF is reduced, measured and made a mask") {
  GifFile file = Simple(2, 2, {0, 3, 0, 3});
  file.images[0].transparent = 3;
  const Bytes gif = MakeGif(file);
  CHECK(Decode(gif, {.size = PixelSize{1, 1}}) == Pixels{128, 0, 0, 128});
  CHECK(Decode(gif, {.mask = true}) == Pixels{255, 0, 255, 0});

  // Only the header is read.
  const auto measured = DecodeImage(std::span(gif).first(13 + 12), {.measure = true});
  REQUIRE(measured.has_value());
  CHECK(measured->bitmap == nullptr);
  CHECK(measured->natural_size == PixelSize{2, 2});
}

TEST_CASE("a local color table comes before the global one") {
  GifFile file = Simple(2, 1, {0, 1});
  file.images[0].palette = {{0, 0, 255}, {255, 255, 255}};
  CHECK(Decode(MakeGif(file)) == GifPixels("bw"));
  file.palette.clear();
  CHECK(Decode(MakeGif(file)) == GifPixels("bw"));
}

TEST_CASE("an image without a color table is an error") {
  GifFile file = Simple(1, 1, {0});
  file.palette.clear();
  CHECK(Failure(MakeGif(file)) == "GIF: an image has no color table");
}

TEST_CASE("the transparent index, and one beyond the table, leave the screen transparent") {
  GifFile file = Simple(3, 1, {0, 1, 2});
  file.images[0].transparent = 1;
  CHECK(Decode(MakeGif(file)) == GifPixels("r.b"));

  // Two colors, and indices up to 255.
  file.images[0] = {.width = 3, .height = 1};
  file.images[0].data = {8, LiteralCodes({1, 2, 255}, 8)};
  file.palette = {{255, 0, 0}, {0, 255, 0}};
  CHECK(Decode(MakeGif(file)) == GifPixels("g.."));
}

TEST_CASE("an interlaced image has its rows in four passes") {
  // The rows of the screen in the order of the file: 0, 8, 4, 2, 6, 1, 3, 5, 7, 9.
  GifFile file = Simple(1, 10, {0, 1, 2, 3, 0, 1, 2, 3, 0, 1});
  file.images[0].interlaced = true;
  CHECK(Decode(MakeGif(file)) == GifPixels("rgwbbwrrgg"));

  // Lower than the passes are apart.
  GifFile low = Simple(1, 3, {0, 1, 2});
  low.images[0].interlaced = true;
  CHECK(Decode(MakeGif(low)) == GifPixels("rbg"));
}

TEST_CASE("an image is placed on the screen, and clipped to it") {
  const auto place = [](int left, int top, int width, int height) {
    GifFile file = Simple(3, 2, {});
    file.images[0] = {.left = left, .top = top, .width = width, .height = height};
    for (int i = 0; i < width * height; ++i) {
      file.images[0].indices.push_back(static_cast<uint8_t>(i % 4));
    }
    return Decode(MakeGif(file));
  };
  CHECK(place(1, 1, 2, 1) == GifPixels("....rg"));
  CHECK(place(2, 1, 4, 3) == GifPixels(".....r"));
  CHECK(place(0, 0, 4, 3) == GifPixels("rgbrgb"));
  CHECK(place(3, 0, 2, 2) == GifPixels("......"));
  CHECK(place(0, 2, 2, 2) == GifPixels("......"));
  CHECK(place(65535, 65535, 2, 2) == GifPixels("......"));
  CHECK(place(0, 0, 0, 0) == GifPixels("......"));
}

TEST_CASE("LZW codes grow with the table") {
  // After 0, 1 and 2 the table has 8 strings, and the codes take 4 bits.
  const Bytes gif = FromCodes(4, {{4, 3}, {0, 3}, {1, 3}, {2, 3}, {3, 4}, {5, 4}});
  CHECK(Decode(gif) == GifPixels("rgbw"));
}

TEST_CASE("an LZW code may name the string that it adds") {
  const Bytes gif = FromCodes(6, {{4, 3}, {1, 3}, {6, 3}, {7, 3}, {5, 4}});
  CHECK(Decode(gif) == GifPixels("gggggg"));
}

TEST_CASE("the rest of a string beyond the image is dropped") {
  CHECK(Decode(FromCodes(2, {{4, 3}, {1, 3}, {6, 3}, {5, 3}})) == GifPixels("gg"));
  CHECK(Decode(FromCodes(1, {{4, 3}, {1, 3}, {2, 3}})) == GifPixels("g"));
}

TEST_CASE("a full LZW table stays until it is cleared") {
  std::vector<uint8_t> indices(5000);
  for (size_t i = 0; i < indices.size(); ++i) {
    indices[i] = static_cast<uint8_t>(i % 251);
  }
  GifPalette palette;
  for (int i = 0; i < 256; ++i) {
    palette.push_back({static_cast<uint8_t>(i), 0, 0});
  }
  // The last string of the table is that of the indices 3837 and 3838.
  GifFile file{.width = 5002, .height = 1, .palette = palette, .images = {{.width = 5002}}};
  file.images[0].data = {8, LiteralCodes(indices, 8, 0, {4095})};
  const Pixels pixels = Decode(MakeGif(file));
  REQUIRE(pixels.size() == 5002 * 4);
  for (size_t i = 0; i < indices.size(); ++i) {
    CAPTURE(i);
    REQUIRE(pixels[i * 4] == indices[i]);
  }
  CHECK(pixels[5000 * 4] == indices[3837]);
  CHECK(pixels[5001 * 4] == indices[3838]);
}

TEST_CASE("compressed images of every code size are decoded, the table cleared or left full") {
  // The same images in every run, so that a failure repeats.
  std::mt19937 random(2);  // NOLINT(bugprone-random-generator-seed)
  for (int min_code_size = 2; min_code_size <= 8; ++min_code_size) {
    const uint32_t colors = 1U << static_cast<uint32_t>(min_code_size);
    GifPalette palette;
    for (uint32_t i = 0; i < colors; ++i) {
      palette.push_back({static_cast<uint8_t>(i), 0, 0});
    }
    // Noise, which fills the table, and runs, which make long strings.
    for (const uint32_t run : {1U, 40U}) {
      std::vector<uint8_t> indices(size_t{300} * 200);
      uint8_t index = 0;
      for (uint8_t& pixel : indices) {
        if (random() % run == 0) {
          index = static_cast<uint8_t>(random() % colors);
        }
        pixel = index;
      }
      for (const bool clear_when_full : {false, true}) {
        CAPTURE(min_code_size);
        CAPTURE(run);
        CAPTURE(clear_when_full);
        GifFile file{.width = 300,
                     .height = 200,
                     .palette = palette,
                     .images = {{.width = 300, .height = 200}}};
        file.images[0].data = {min_code_size, CompressLzw(indices, min_code_size, clear_when_full)};
        const Pixels pixels = Decode(MakeGif(file));
        REQUIRE(pixels.size() == indices.size() * 4);
        size_t wrong = 0;
        for (size_t i = 0; i < indices.size(); ++i) {
          wrong += pixels[i * 4] != indices[i] || pixels[(i * 4) + 3] != 255 ? 1 : 0;
        }
        CHECK(wrong == 0);
      }
    }
  }
}

TEST_CASE("an LZW code that the table does not have is an error") {
  const std::string broken = "GIF: the image data is broken";
  // After one string, 6 is the one being added and 7 is not there.
  CHECK(Failure(FromCodes(4, {{4, 3}, {1, 3}, {7, 3}, {5, 3}})) == broken);
  // The first code after a clear code must be an index.
  CHECK(Failure(FromCodes(4, {{4, 3}, {6, 3}, {5, 3}})) == broken);
  CHECK(Failure(FromCodes(4, {{6, 3}, {5, 3}})) == broken);
}

TEST_CASE("the minimum code size is from 2 to 8") {
  for (const int size : {0, 1, 9, 12, 255}) {
    CAPTURE(size);
    CHECK(Failure(FromCodes(1, {{4, 3}, {1, 3}, {5, 3}}, size)) == "GIF: the image data is broken");
  }
}

TEST_CASE("image data with too few pixels is an error") {
  CHECK(Failure(FromCodes(4, {{4, 3}, {1, 3}, {5, 3}})) == "GIF: the file is cut off");
  CHECK(Failure(FromCodes(4, {})) == "GIF: the file is cut off");
}

TEST_CASE("the rows of an image below the screen are not decompressed") {
  // Two rows of an image that claims four, on a screen of two.
  GifFile file = Simple(2, 2, {});
  file.images[0] = {.width = 2, .height = 4};
  file.images[0].data = {2, PackCodes({{4, 3}, {0, 3}, {1, 3}, {4, 3}, {2, 3}, {3, 3}, {5, 3}})};
  CHECK(Decode(MakeGif(file)) == GifPixels("rgbw"));

  // Nothing of an image beyond the screen is read, also if it is interlaced.
  file.images[0] = {.left = 2, .width = 2, .height = 2};
  file.images[0].data = {2, PackCodes({{7, 3}})};
  CHECK(Decode(MakeGif(file)) == GifPixels("...."));
  file.images[0].interlaced = true;
  CHECK(Decode(MakeGif(file)) == GifPixels("...."));

  // An interlaced image on the screen has its rows out of order, so all must be there.
  file.images[0] = {.width = 2, .height = 4, .interlaced = true};
  file.images[0].data = {2, PackCodes({{4, 3}, {0, 3}, {1, 3}, {4, 3}, {2, 3}, {3, 3}, {5, 3}})};
  CHECK(Failure(MakeGif(file)) == "GIF: the file is cut off");
}

TEST_CASE("a GIF without an image is an error") {
  GifFile file = Simple(1, 1, {});
  file.images.clear();
  CHECK(Failure(MakeGif(file)) == "GIF: there is no image");
  file.trailer = false;
  CHECK(Failure(MakeGif(file)) == "GIF: there is no image");
}

TEST_CASE("a huge screen or image is refused before its pixels are allocated") {
  GifFile file = Simple(1, 1, {0});
  file.width = 16385;
  CHECK(Failure(MakeGif(file)) == "image size 16385x1 is not supported");
  file.width = 16000;
  file.height = 16000;
  CHECK(Failure(MakeGif(file)) == "image size 16000x16000 is not supported");
  file.width = 0;
  CHECK(Failure(MakeGif(file)) == "image size 0x16000 is not supported");

  file = Simple(1, 1, {0});
  file.images[0].width = 65535;
  file.images[0].height = 65535;
  file.images[0].data = {2, PackCodes({{4, 3}, {1, 3}, {5, 3}})};
  CHECK(Failure(MakeGif(file)) == "GIF: an image is too large");
}

TEST_CASE("other extensions are passed over, and only the trailer may be missing") {
  GifFile file = Simple(2, 1, {0, 1});
  file.loops = 0;
  Bytes gif = MakeGif(file);
  // A comment and a plain text extension before the trailer.
  const Bytes comment{std::byte{0x21}, std::byte{0xFE}, std::byte{2},
                      std::byte{'h'},  std::byte{'i'},  std::byte{0}};
  const Bytes text{std::byte{0x21}, std::byte{0x01}, std::byte{1}, std::byte{'a'}, std::byte{0}};
  gif.insert(gif.end() - 1, comment.begin(), comment.end());
  gif.insert(gif.end() - 1, text.begin(), text.end());
  CHECK(Decode(gif) == GifPixels("rg"));

  file.trailer = false;
  CHECK(Decode(MakeGif(file)) == GifPixels("rg"));
}

GifFile Mixed() {
  GifFile file{.width = 5, .height = 5, .palette = kColors, .loops = 2};
  file.images.push_back({.width = 5, .height = 5, .interlaced = true, .transparent = 1});
  file.images[0].indices = {0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0,
                            1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0};
  file.images.push_back({.left = 1, .top = 2, .width = 3, .height = 2, .palette = kColors});
  return file;
}

TEST_CASE("a GIF cut off in its first image is an error") {
  GifFile file = Mixed();
  file.images.resize(1);
  const Bytes gif = MakeGif(file);
  for (size_t length = 0; length < gif.size(); ++length) {
    CAPTURE(length);
    // Only the trailer may be missing.
    CHECK(DecodeImage(std::span(gif).first(length), {}).has_value() == (length == gif.size() - 1));
  }
}

TEST_CASE("corrupt GIFs do not crash") {
  const Bytes gif = MakeGif(Mixed());
  const auto check = [](const Bytes& broken) {
    const auto decoded = DecodeImage(broken, {.size = PixelSize{3, 3}});
    CHECK((decoded.has_value() || !decoded.error().message.empty()));
  };
  for (size_t at = 0; at < gif.size(); ++at) {
    for (const int flip : {0x01, 0x80, 0xFF}) {
      Bytes broken = gif;
      broken[at] ^= static_cast<std::byte>(flip);
      check(broken);
    }
  }
  // The same changes in every run, so that a failure repeats.
  std::mt19937 random(1);  // NOLINT(bugprone-random-generator-seed)
  for (int round = 0; round < 3000; ++round) {
    Bytes broken = gif;
    for (int change = 0; change < 1 + (round % 8); ++change) {
      // Not the signature, or it is not a GIF any more.
      broken[6 + (random() % (broken.size() - 6))] = static_cast<std::byte>(random() & 0xFF);
    }
    // Screens of up to 256 MiB would only slow the test down.
    if (std::to_integer<int>(broken[7]) > 3 || std::to_integer<int>(broken[9]) > 3) {
      continue;
    }
    check(broken);
  }
}

}  // namespace
}  // namespace mimikit
