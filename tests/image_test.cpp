#include "mimikit/image.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <doctest/doctest.h>
#include <png.h>
#include <turbojpeg.h>
#include <webp/encode.h>

#include "core/pixel_size.hpp"
#include "image/decoder.hpp"
#include "image/image_state.hpp"
#include "image/raster.hpp"
#include "mimikit/app.hpp"
#include "mimikit/signal.hpp"
#include "scene/bitmap.hpp"
#include "webp_builder.hpp"

namespace mimikit {
namespace {

using Bytes = std::vector<std::byte>;
using Pixels = std::vector<uint8_t>;

// A PNG of `pixels` in one of the formats of libpng's simplified API.
Bytes MakePng(uint32_t width, uint32_t height, uint32_t format, const void* pixels,
              const void* colormap = nullptr, uint32_t colors = 0) {
  png_image image{};
  image.version = PNG_IMAGE_VERSION;
  image.width = width;
  image.height = height;
  image.format = format;
  image.colormap_entries = colors;
  png_alloc_size_t size = 0;
  REQUIRE(png_image_write_to_memory(&image, nullptr, &size, 0, pixels, 0, colormap) != 0);
  Bytes png(size);
  REQUIRE(png_image_write_to_memory(&image, png.data(), &size, 0, pixels, 0, colormap) != 0);
  png.resize(size);
  return png;
}

Bytes MakeRgbaPng(uint32_t width, uint32_t height, const Pixels& pixels) {
  return MakePng(width, height, PNG_FORMAT_RGBA, pixels.data());
}

// Pixels that differ from their neighbours, so that the data does not compress away.
Pixels Noise(size_t size) {
  Pixels pixels(size);
  uint32_t state = 1;
  for (uint8_t& byte : pixels) {
    state = (state * 1103515245) + 12345;
    byte = static_cast<uint8_t>(state >> 16);
  }
  return pixels;
}

// A JPEG of an image of one color, in RGB or CMYK.
Bytes MakeJpeg(int width, int height, const Pixels& color) {
  Pixels pixels;
  for (int i = 0; i < width * height; ++i) {
    pixels.insert(pixels.end(), color.begin(), color.end());
  }
  const std::unique_ptr<void, decltype(&tj3Destroy)> handle(tj3Init(TJINIT_COMPRESS), &tj3Destroy);
  tj3Set(handle.get(), TJPARAM_QUALITY, 100);
  tj3Set(handle.get(), TJPARAM_SUBSAMP, TJSAMP_444);
  unsigned char* data = nullptr;
  size_t size = 0;
  const int format = color.size() == 4 ? TJPF_CMYK : TJPF_RGB;
  REQUIRE(tj3Compress8(handle.get(), pixels.data(), width, 0, height, format, &data, &size) == 0);
  const auto bytes = std::as_bytes(std::span(data, size));
  Bytes jpeg(bytes.begin(), bytes.end());
  tj3Free(data);
  return jpeg;
}

void Append(Bytes& bytes, std::initializer_list<int> more) {
  for (const int byte : more) {
    bytes.push_back(static_cast<std::byte>(byte));
  }
}

// Puts an EXIF segment with this orientation at the start of a JPEG.
Bytes WithOrientation(Bytes jpeg, int orientation) {
  Bytes exif;
  Append(exif, {0xFF, 0xE1, 0, 34, 'E', 'x', 'i', 'f', 0, 0});
  Append(exif, {'M', 'M', 0, 42, 0, 0, 0, 8, 0, 1});                // The header and one entry.
  Append(exif, {1, 0x12, 0, 3, 0, 0, 0, 1, 0, orientation, 0, 0});  // The orientation.
  Append(exif, {0, 0, 0, 0});                                       // No other directory.
  jpeg.insert(jpeg.begin() + 2, exif.begin(), exif.end());
  return jpeg;
}

uint32_t Crc(std::span<const std::byte> data) {
  uint32_t crc = 0xFFFFFFFF;
  for (const std::byte byte : data) {
    crc ^= std::to_integer<uint32_t>(byte);
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320 : 0);
    }
  }
  return ~crc;
}

void AppendBig(Bytes& bytes, uint32_t value) {
  Append(bytes, {static_cast<int>(value >> 24), static_cast<int>(value >> 16 & 0xFF),
                 static_cast<int>(value >> 8 & 0xFF), static_cast<int>(value & 0xFF)});
}

void AppendChunk(Bytes& png, const std::string& type, const Bytes& data) {
  Bytes chunk;
  for (const char c : type) {
    chunk.push_back(static_cast<std::byte>(c));
  }
  chunk.insert(chunk.end(), data.begin(), data.end());
  AppendBig(png, static_cast<uint32_t>(data.size()));
  png.insert(png.end(), chunk.begin(), chunk.end());
  AppendBig(png, Crc(chunk));
}

// A gray PNG made by hand, without the gamma that libpng writes: `rows` has a filter byte before
// each row, and is stored uncompressed.
Bytes MakeRawGrayPng(uint32_t width, uint32_t height, int depth, const Bytes& rows) {
  Bytes png;
  Append(png, {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'});
  Bytes header;
  AppendBig(header, width);
  AppendBig(header, height);
  Append(header, {depth, 0, 0, 0, 0});
  AppendChunk(png, "IHDR", header);
  const int size = static_cast<int>(rows.size());
  Bytes zlib;
  Append(zlib, {0x78, 0x01, 1, size & 0xFF, size >> 8, ~size & 0xFF, (~size >> 8) & 0xFF});
  zlib.insert(zlib.end(), rows.begin(), rows.end());
  uint32_t a = 1;
  uint32_t b = 0;
  for (const std::byte byte : rows) {
    a = (a + std::to_integer<uint32_t>(byte)) % 65521;
    b = (b + a) % 65521;
  }
  AppendBig(zlib, b << 16 | a);
  AppendChunk(png, "IDAT", zlib);
  AppendChunk(png, "IEND", {});
  return png;
}

// A lossless WebP of straight RGBA, keeping also the colors that are not seen.
Bytes MakeWebp(int width, int height, const Pixels& pixels) {
  WebPConfig config;
  WebPPicture picture;
  WebPMemoryWriter writer;
  REQUIRE(WebPConfigInit(&config) != 0);
  REQUIRE(WebPPictureInit(&picture) != 0);
  WebPMemoryWriterInit(&writer);
  config.lossless = 1;
  config.exact = 1;
  picture.use_argb = 1;
  picture.width = width;
  picture.height = height;
  picture.writer = WebPMemoryWrite;
  picture.custom_ptr = &writer;
  REQUIRE(WebPPictureImportRGBA(&picture, pixels.data(), width * 4) != 0);
  REQUIRE(WebPEncode(&config, &picture) != 0);
  const auto bytes = std::as_bytes(std::span(writer.mem, writer.size));
  Bytes webp(bytes.begin(), bytes.end());
  WebPPictureFree(&picture);
  WebPMemoryWriterClear(&writer);
  return webp;
}

// A lossy one, with alpha.
Bytes MakeLossyWebp(int width, int height, const Pixels& pixels) {
  uint8_t* data = nullptr;
  const size_t size = WebPEncodeRGBA(pixels.data(), width, height, width * 4, 90, &data);
  REQUIRE(size > 0);
  const auto bytes = std::as_bytes(std::span(data, size));
  Bytes webp(bytes.begin(), bytes.end());
  WebPFree(data);
  return webp;
}

DecodedImage Decode(const Bytes& data, const DecodeRequest& request = {}) {
  auto decoded = DecodeImage(data, request);
  REQUIRE_MESSAGE(decoded.has_value(), decoded.error().message);
  return *std::move(decoded);
}

Pixels PixelsOf(const DecodedImage& image) {
  return {image.bitmap->pixels().begin(), image.bitmap->pixels().end()};
}

// Whether every byte is within a few steps, as JPEG does not keep colors exactly.
bool Near(std::span<const uint8_t> pixels, std::initializer_list<uint8_t> expected) {
  return std::ranges::equal(pixels, expected,
                            [](uint8_t a, uint8_t b) { return std::abs(a - b) <= 3; });
}

TEST_CASE("a PNG is premultiplied") {
  const DecodedImage image =
    Decode(MakeRgbaPng(3, 1, {200, 100, 50, 255, 200, 100, 50, 128, 200, 100, 50, 0}));
  CHECK(image.natural_size == PixelSize{3, 1});
  CHECK(image.bitmap->size() == PixelSize{3, 1});
  CHECK(image.bitmap->format() == BitmapFormat::kRgba);
  CHECK(PixelsOf(image) == Pixels{200, 100, 50, 255, 100, 50, 25, 128, 0, 0, 0, 0});
}

TEST_CASE("each bitmap has its own id") {
  const Bytes png = MakeRgbaPng(1, 1, {1, 2, 3, 255});
  CHECK(Decode(png).bitmap->id() != Decode(png).bitmap->id());
}

TEST_CASE("gray and palette PNGs become RGBA") {
  const Pixels gray{0, 255};
  CHECK(PixelsOf(Decode(MakePng(2, 1, PNG_FORMAT_GRAY, gray.data()))) ==
        Pixels{0, 0, 0, 255, 255, 255, 255, 255});

  const Pixels gray_alpha{255, 128};
  CHECK(PixelsOf(Decode(MakePng(1, 1, PNG_FORMAT_GA, gray_alpha.data()))) ==
        Pixels{128, 128, 128, 128});

  const Pixels colormap{255, 0, 0, 255, 0, 0, 255, 0};
  const Pixels indices{1, 0};
  CHECK(PixelsOf(Decode(MakePng(2, 1, PNG_FORMAT_RGBA_COLORMAP, indices.data(), colormap.data(),
                                2))) == Pixels{0, 0, 0, 0, 255, 0, 0, 255});
}

TEST_CASE("16-bit PNGs become 8 bits") {
  // Linear, as its gamma says.
  const std::array<uint16_t, 3> linear{65535, 32768, 0};
  CHECK(Near(Decode(MakePng(1, 1, PNG_FORMAT_LINEAR_RGB, linear.data())).bitmap->pixels(),
             {255, 188, 0, 255}));

  // Without a gamma the values are sRGB already.
  Bytes rows;
  Append(rows, {0, 0x80, 0x00});
  CHECK(Near(Decode(MakeRawGrayPng(1, 1, 16, rows)).bitmap->pixels(), {128, 128, 128, 255}));
}

TEST_CASE("an image is reduced by halving while both sides stay large enough") {
  CHECK(ReducedSize({400, 200}, std::nullopt) == PixelSize{400, 200});
  CHECK(ReducedSize({400, 200}, PixelSize{100, 50}) == PixelSize{100, 50});
  CHECK(ReducedSize({400, 200}, PixelSize{101, 20}) == PixelSize{200, 100});
  CHECK(ReducedSize({400, 200}, PixelSize{900, 900}) == PixelSize{400, 200});
  CHECK(ReducedSize({5, 3}, PixelSize{3, 2}) == PixelSize{3, 2});
  CHECK(ReducedSize({5, 3}, PixelSize{0, 0}) == PixelSize{1, 1});

  // Premultiplied pixels are averaged, so what is not seen does not color the rest.
  const Bytes png = MakeRgbaPng(2, 2,
                                {255, 0, 0, 255, 0, 255, 0, 0,  //
                                 255, 0, 0, 255, 0, 255, 0, 0});
  const DecodedImage image = Decode(png, {.size = PixelSize{1, 1}});
  CHECK(image.natural_size == PixelSize{2, 2});
  CHECK(PixelsOf(image) == Pixels{128, 0, 0, 128});

  // An odd last column stands for itself.
  const Bytes odd = MakeRgbaPng(3, 1, {10, 0, 0, 255, 20, 0, 0, 255, 90, 0, 0, 255});
  CHECK(PixelsOf(Decode(odd, {.size = PixelSize{2, 1}})) == Pixels{15, 0, 0, 255, 90, 0, 0, 255});
}

TEST_CASE("a mask keeps only the alpha") {
  const DecodedImage image =
    Decode(MakeRgbaPng(2, 1, {200, 100, 50, 255, 200, 100, 50, 7}), {.mask = true});
  CHECK(image.bitmap->format() == BitmapFormat::kMask);
  CHECK(PixelsOf(image) == Pixels{255, 7});
  CHECK(PixelsOf(Decode(MakeJpeg(2, 2, {9, 9, 9}), {.mask = true})) == Pixels{255, 255, 255, 255});
}

TEST_CASE("a JPEG is decoded and reduced") {
  const Bytes jpeg = MakeJpeg(100, 36, {200, 100, 50});
  const DecodedImage whole = Decode(jpeg);
  CHECK(whole.natural_size == PixelSize{100, 36});
  CHECK(whole.bitmap->size() == PixelSize{100, 36});
  CHECK(Near(whole.bitmap->pixels().first(4), {200, 100, 50, 255}));
  // By the decoder alone, and further than it can.
  CHECK(Decode(jpeg, {.size = PixelSize{25, 9}}).bitmap->size() == PixelSize{25, 9});
  const DecodedImage tiny = Decode(jpeg, {.size = PixelSize{4, 2}});
  CHECK(tiny.bitmap->size() == PixelSize{4, 2});
  CHECK(Near(tiny.bitmap->pixels().first(4), {200, 100, 50, 255}));
}

TEST_CASE("a CMYK JPEG is shown in RGB") {
  // Inverted, as in all such files: 255 is no ink.
  const DecodedImage image = Decode(MakeJpeg(8, 8, {255, 128, 0, 255}));
  CHECK(Near(image.bitmap->pixels().first(4), {255, 128, 0, 255}));
  const DecodedImage dark = Decode(MakeJpeg(8, 8, {255, 128, 0, 128}));
  CHECK(Near(dark.bitmap->pixels().first(4), {128, 64, 0, 255}));
}

TEST_CASE("a slightly broken JPEG is shown") {
  Bytes jpeg = MakeJpeg(16, 16, {200, 100, 50});
  // Bytes before the end of the data that belong to nothing.
  const std::array<std::byte, 5> extra{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4},
                                       std::byte{5}};
  jpeg.insert(jpeg.end() - 2, extra.begin(), extra.end());
  CHECK(Near(Decode(jpeg).bitmap->pixels().first(4), {200, 100, 50, 255}));
}

TEST_CASE("a JPEG too broken to show anything is an error, not an empty picture") {
  for (const size_t channels : {3, 4}) {
    CAPTURE(channels);
    const std::unique_ptr<void, decltype(&tj3Destroy)> handle(tj3Init(TJINIT_COMPRESS),
                                                              &tj3Destroy);
    tj3Set(handle.get(), TJPARAM_QUALITY, 90);
    tj3Set(handle.get(), TJPARAM_SUBSAMP, TJSAMP_444);
    tj3Set(handle.get(), TJPARAM_PROGRESSIVE, 1);
    unsigned char* made = nullptr;
    size_t size = 0;
    const Pixels noise = Noise(16 * 16 * channels);
    REQUIRE(tj3Compress8(handle.get(), noise.data(), 16, 0, 16,
                         channels == 4 ? TJPF_CMYK : TJPF_RGB, &made, &size) == 0);
    const auto bytes = std::as_bytes(std::span(made, size));
    const Bytes jpeg(bytes.begin(), bytes.end());
    tj3Free(made);
    // Garbage in a scan is only a warning, and then a wrong table between two of them is fatal.
    for (size_t at = 2; at < jpeg.size() - 2; ++at) {
      Bytes broken = jpeg;
      broken[at] ^= std::byte{0x80};
      const std::array<std::byte, 5> garbage{std::byte{0xFF}, std::byte{0xC4}, std::byte{0},
                                             std::byte{3}, std::byte{0x77}};
      std::ranges::copy(garbage, broken.end() - 40);
      CAPTURE(at);
      CHECK_FALSE(DecodeImage(broken, {}).has_value());
    }
  }
}

TEST_CASE("a JPEG is turned as its EXIF orientation says") {
  // Left half white, right half black.
  Pixels pixels;
  for (int y = 0; y < 16; ++y) {
    for (int x = 0; x < 32; ++x) {
      pixels.insert(pixels.end(), 3, x < 16 ? 255 : 0);
    }
  }
  const std::unique_ptr<void, decltype(&tj3Destroy)> handle(tj3Init(TJINIT_COMPRESS), &tj3Destroy);
  tj3Set(handle.get(), TJPARAM_QUALITY, 100);
  tj3Set(handle.get(), TJPARAM_SUBSAMP, TJSAMP_444);
  unsigned char* data = nullptr;
  size_t size = 0;
  REQUIRE(tj3Compress8(handle.get(), pixels.data(), 32, 0, 16, TJPF_RGB, &data, &size) == 0);
  const auto bytes = std::as_bytes(std::span(data, size));
  const Bytes jpeg(bytes.begin(), bytes.end());
  tj3Free(data);

  // Where the white half ends up: the pixel at the top left, and the one at the bottom right.
  struct Case {
    int orientation;
    PixelSize size;
    bool white_first;
  };
  for (const Case& c : std::initializer_list<Case>{{1, {32, 16}, true},
                                                   {2, {32, 16}, false},
                                                   {3, {32, 16}, false},
                                                   {4, {32, 16}, true},
                                                   {5, {16, 32}, true},
                                                   {6, {16, 32}, true},
                                                   {7, {16, 32}, false},
                                                   {8, {16, 32}, false}}) {
    CAPTURE(c.orientation);
    const DecodedImage image = Decode(WithOrientation(jpeg, c.orientation));
    CHECK(image.natural_size == c.size);
    CHECK(image.bitmap->size() == c.size);
    CHECK((image.bitmap->pixels().front() > 128) == c.white_first);
    CHECK((image.bitmap->pixels()[image.bitmap->pixels().size() - 4] > 128) != c.white_first);
  }
  // The wanted size is that of the turned image.
  CHECK(Decode(WithOrientation(jpeg, 6), {.size = PixelSize{8, 16}}).bitmap->size() ==
        PixelSize{8, 16});
}

TEST_CASE("truncated files are an error") {
  const Bytes png = MakeRgbaPng(8, 8, Noise(8 * 8 * 4));
  // Without the whole IEND chunk all pixels are still there, so only shorter ones must fail.
  for (size_t length = 0; length < png.size(); ++length) {
    CAPTURE(length);
    const auto decoded = DecodeImage(std::span(png).first(length), {});
    CHECK((!decoded.has_value() || length >= png.size() - 12));
  }
  const Bytes jpeg = WithOrientation(MakeJpeg(16, 16, {1, 2, 3}), 6);
  for (size_t length = 0; length < jpeg.size(); ++length) {
    CAPTURE(length);
    CHECK_FALSE(DecodeImage(std::span(jpeg).first(length), {}).has_value());
  }
}

TEST_CASE("corrupt files do not crash") {
  for (const Bytes& file :
       {MakeRgbaPng(8, 8, Noise(8 * 8 * 4)), WithOrientation(MakeJpeg(16, 16, {1, 2, 3}), 6)}) {
    for (size_t at = 0; at < file.size(); ++at) {
      for (const int flip : {0x01, 0x80, 0xFF}) {
        Bytes broken = file;
        broken[at] ^= static_cast<std::byte>(flip);
        const auto decoded = DecodeImage(broken, {.size = PixelSize{3, 3}});
        CHECK((decoded.has_value() || !decoded.error().message.empty()));
      }
    }
  }
}

TEST_CASE("a header that claims a huge image is refused before its pixels are allocated") {
  Bytes rows;
  Append(rows, {0, 0});
  // Too wide, too high, and too many pixels.
  CHECK_FALSE(DecodeImage(MakeRawGrayPng(kMaxImageSide + 1, 1, 8, rows), {}).has_value());
  CHECK_FALSE(DecodeImage(MakeRawGrayPng(1, 1000000, 8, rows), {}).has_value());
  CHECK_FALSE(DecodeImage(MakeRawGrayPng(16000, 16000, 8, rows), {}).has_value());

  // The sizes in the frame header of a JPEG, after its marker, length and precision.
  Bytes jpeg = MakeJpeg(8, 8, {1, 2, 3});
  const std::array<std::byte, 2> frame{std::byte{0xFF}, std::byte{0xC0}};
  const auto found = std::ranges::search(jpeg, frame);
  REQUIRE(!found.empty());
  std::fill_n(found.begin() + 5, 4, std::byte{0xFF});
  CHECK_FALSE(DecodeImage(jpeg, {}).has_value());
}

TEST_CASE("a lossless WebP keeps its pixels, premultiplied") {
  const DecodedImage image =
    Decode(MakeWebp(3, 1, {200, 100, 50, 255, 200, 100, 50, 128, 200, 100, 50, 0}));
  CHECK(image.natural_size == PixelSize{3, 1});
  CHECK(image.bitmap->size() == PixelSize{3, 1});
  CHECK(image.bitmap->format() == BitmapFormat::kRgba);
  CHECK(PixelsOf(image) == Pixels{200, 100, 50, 255, 100, 50, 25, 128, 0, 0, 0, 0});

  const Pixels noise = Noise(size_t{16} * 9 * 4);
  CHECK(PixelsOf(Decode(MakeWebp(16, 9, noise))) == PixelsOf(Decode(MakeRgbaPng(16, 9, noise))));
}

TEST_CASE("a lossy WebP is decoded with its alpha") {
  Pixels pixels;
  for (int i = 0; i < 16 * 16; ++i) {
    pixels.insert(pixels.end(), {200, 100, 50, 128});
  }
  const DecodedImage image = Decode(MakeLossyWebp(16, 16, pixels));
  CHECK(image.bitmap->size() == PixelSize{16, 16});
  CHECK(Near(image.bitmap->pixels().first(4), {100, 50, 25, 128}));
}

TEST_CASE("a WebP is reduced, measured and made a mask") {
  const Bytes webp = MakeWebp(2, 2,
                              {255, 0, 0, 255, 0, 255, 0, 0,  //
                               255, 0, 0, 255, 0, 255, 0, 0});
  const DecodedImage reduced = Decode(webp, {.size = PixelSize{1, 1}});
  CHECK(reduced.natural_size == PixelSize{2, 2});
  CHECK(PixelsOf(reduced) == Pixels{128, 0, 0, 128});

  const DecodedImage mask = Decode(webp, {.mask = true});
  CHECK(mask.bitmap->format() == BitmapFormat::kMask);
  CHECK(PixelsOf(mask) == Pixels{255, 0, 255, 0});

  const DecodedImage measured = Decode(webp, {.measure = true});
  CHECK(measured.bitmap == nullptr);
  CHECK(measured.natural_size == PixelSize{2, 2});
}

// Two frames of 4x2, which differ.
Bytes TwoFrameWebp() {
  Pixels first;
  Pixels second;
  for (int i = 0; i < 4 * 2; ++i) {
    first.insert(first.end(), {200, 100, 50, static_cast<uint8_t>(i < 4 ? 255 : 0)});
    second.insert(second.end(), {1, 2, 3, 255});
  }
  return MakeAnimatedWebp(4, 2, {{.pixels = first}, {.pixels = second}});
}

TEST_CASE("an animated WebP gives its first frame") {
  const DecodedImage image = Decode(TwoFrameWebp());
  CHECK(image.natural_size == PixelSize{4, 2});
  CHECK(image.bitmap->size() == PixelSize{4, 2});
  CHECK(std::ranges::equal(image.bitmap->pixels().first(4), Pixels{200, 100, 50, 255}));
  CHECK(std::ranges::equal(image.bitmap->pixels().last(4), Pixels{0, 0, 0, 0}));
}

TEST_CASE("truncated and corrupt WebPs do not crash") {
  Pixels pixels = Noise(size_t{8} * 8 * 4);
  for (const Bytes& file : {MakeWebp(8, 8, pixels), MakeLossyWebp(8, 8, pixels), TwoFrameWebp()}) {
    for (size_t length = 0; length < file.size(); ++length) {
      CAPTURE(length);
      CHECK_FALSE(DecodeImage(std::span(file).first(length), {}).has_value());
    }
    for (size_t at = 0; at < file.size(); ++at) {
      for (const int flip : {0x01, 0x80, 0xFF}) {
        Bytes broken = file;
        broken[at] ^= static_cast<std::byte>(flip);
        const auto decoded = DecodeImage(broken, {.size = PixelSize{3, 3}});
        CHECK((decoded.has_value() || !decoded.error().message.empty()));
      }
    }
  }
}

TEST_CASE("a WebP that claims a huge image is refused before its pixels are allocated") {
  // A lossless header of 16384x16384: 14 bits each of width and height, both less one.
  Bytes lossless;
  Append(lossless, {'R', 'I', 'F', 'F', 18, 0, 0, 0, 'W', 'E', 'B', 'P'});
  Append(lossless, {'V', 'P', '8', 'L', 5, 0, 0, 0, 0x2F, 0xFF, 0xFF, 0xFF, 0x0F, 0});
  const auto decoded = DecodeImage(lossless, {});
  REQUIRE_FALSE(decoded.has_value());
  CHECK(decoded.error().message == "image size 16384x16384 is not supported");

  // The canvas of an animation, 24 bits each, both less one.
  Bytes animated = TwoFrameWebp();
  REQUIRE(animated.size() > 30);
  std::fill_n(animated.begin() + 24, 6, std::byte{0x7F});
  CHECK_FALSE(DecodeImage(animated, {}).has_value());
}

TEST_CASE("unknown data is an error") {
  CHECK_FALSE(DecodeImage({}, {}).has_value());
  CHECK_FALSE(DecodeImage(Bytes(100), {}).has_value());
}

Bytes Text(std::string_view text) {
  const auto bytes = std::as_bytes(std::span(text));
  return {bytes.begin(), bytes.end()};
}

// An SVG of `width` by `height` units around `content`.
std::string Svg(std::string_view content, int width = 4, int height = 2) {
  return std::format(R"(<svg xmlns="http://www.w3.org/2000/svg" width="{}" height="{}">{}</svg>)",
                     width, height, content);
}

constexpr std::string_view kRedHalf = R"(<rect width="2" height="2" fill="#f00"/>)";

TEST_CASE("a premultiplied canvas is not premultiplied again") {
  const std::array<uint8_t, 4> canvas{100, 50, 0, 128};
  const auto bitmap = ToReducedBitmap(canvas, {1, 1}, true, {});
  CHECK(std::ranges::equal(bitmap->pixels(), canvas));
}

TEST_CASE("an SVG is drawn at the wanted size, keeping its shape") {
  const Bytes svg = Text(Svg(kRedHalf));
  const DecodedImage natural = Decode(svg);
  CHECK(natural.scalable);
  CHECK(natural.natural_size == PixelSize{4, 2});
  CHECK(natural.bitmap->size() == PixelSize{4, 2});
  CHECK(PixelsOf(natural).size() == 4 * 2 * 4);
  CHECK(Near(natural.bitmap->pixels().first(4), {255, 0, 0, 255}));
  CHECK(Near(natural.bitmap->pixels().subspan(12, 4), {0, 0, 0, 0}));

  CHECK(Decode(svg, {.size = PixelSize{400, 200}}).bitmap->size() == PixelSize{400, 200});
  CHECK(Decode(svg, {.size = PixelSize{100, 100}}).bitmap->size() == PixelSize{100, 50});
  CHECK(Decode(svg, {.size = PixelSize{100, 10}}).bitmap->size() == PixelSize{20, 10});

  const Bytes faint = Text(Svg(R"(<rect width="4" height="2" fill="#f00" opacity="0.5"/>)"));
  const DecodedImage mask = Decode(faint, {.mask = true});
  CHECK(mask.bitmap->format() == BitmapFormat::kMask);
  CHECK(mask.bitmap->pixels().size() == 8);
  CHECK(Near(mask.bitmap->pixels().first(4), {128, 128, 128, 128}));
  // Premultiplied.
  CHECK(Near(Decode(faint).bitmap->pixels().first(4), {128, 0, 0, 128}));
}

TEST_CASE("an SVG is told by its content") {
  const std::string svg =
    "\xEF\xBB\xBF\n<?xml version=\"1.0\"?>\n<!-- a -->\n<!DOCTYPE svg>\n" + Svg(kRedHalf);
  CHECK(Decode(Text(svg)).bitmap->size() == PixelSize{4, 2});
  CHECK_FALSE(DecodeImage(Text("<html></html>"), {}).has_value());
  CHECK_FALSE(DecodeImage(Text("not <svg/>"), {}).has_value());
  CHECK_FALSE(DecodeImage(Text(R"(<svg xmlns="http://www.w3.org/2000/svg"/>)"), {}).has_value());
}

TEST_CASE("a huge SVG is drawn within the limits") {
  const Bytes svg = Text(Svg(kRedHalf, 100000, 100000));
  CHECK(Decode(svg, {.size = PixelSize{8, 8}}).bitmap->size() == PixelSize{8, 8});
  CHECK(FittedSize({100000, 100000}, std::nullopt) == PixelSize{8192, 8192});
  CHECK(FittedSize({100000, 10}, std::nullopt) == PixelSize{kMaxImageSide, 2});
}

// Whether something is drawn.
bool Drawn(const std::string& svg) {
  const DecodedImage image = Decode(Text(svg), {.mask = true});
  return std::ranges::any_of(image.bitmap->pixels(), [](uint8_t alpha) { return alpha != 0; });
}

TEST_CASE("an SVG may have arcs that end where they start") {
  const auto path = [](std::string_view d) {
    return Svg(std::format(R"(<path d="{}"/>)", d), 64, 64);
  };
  // A division by the distance between the ends must not get in here.
  for (const char* d : {
         "M36 36A5 5 0 0 1 41.2 36.2A5 5 0 0 1 41.2 36.2L50 60Z",
         // Without a new command, separators or a space after the flags.
         "M36 36A5 5 0 0141.2 36.2 5 5.0 0 0141.2 36.2L50 60Z",
         "M8 29a35 35 0 0 1 31.6795-6.70163a+9,9e0,145,1,0,0,0z",
         // The end of the first arc is further off than the second one is large.
         "M4.2 1.8a7.6 7.6 27.9 1 0 6.40818e-05 0a2.2 2.2 335.6 1 0 -3.06647e-06 0L40 40V0z",
         "M0 0H40V40H0ZA5 5 0 0 1 1e-22 0Z",
       }) {
    CAPTURE(d);
    CHECK(Drawn(path(d)));
  }
  CHECK(Drawn(path("M36&#32;36A5 5 0 0 1 41.2 36.2A5 5 0 0 1 41.2 36.2L50 60Z")));
}

TEST_CASE("the arcs of an SVG keep their shape") {
  // How much of the picture a path in a square of `size` covers, in percent.
  const auto covered = [](int size, std::string_view d) {
    const std::string svg = std::format(
      R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {0} {0}"><path d="{1}"/></svg>)",
      size, d);
    const DecodedImage image = Decode(Text(svg), {.size = PixelSize{100, 100}, .mask = true});
    double sum = 0;
    for (const uint8_t alpha : image.bitmap->pixels()) {
      sum += alpha / 255.0;
    }
    return sum * 100 / static_cast<double>(image.bitmap->pixels().size());
  };
  struct Case {
    int size;
    const char* d;
    double percent;
  };
  constexpr double kThreeQuarters = ((std::numbers::pi * 0.75) + 0.5) / 16 * 100;
  const Case cases[] = {
    // Whole circles that nearly close, also after another arc.
    {1024, "M512 0A512 512 0 1 1 511.9999 0Z", 78.5},
    {512, "M256 0a256 256 0 1 1-.0001 0Z", 78.5},
    {24, "M12 0a12 12 0 1 1-.000001 0Z", 78.5},
    {64, "M0 32a32 32 0 1 1 64 0M64 32a32 32 0 1 1-64 0", 78.5},
    {64, "M0 32A32 32 0 0 1 64 32 32 32 0 0 1 0 32M0 0", 78.5},
    // The four arcs between two points.
    {64, "M32 0A32 32 0 0 1 64 32Z", 7.13},
    {64, "M32 0A32 32 0 0 0 64 32Z", 7.13},
    {64, "M16 32A16 16 0 1 1 32 48Z", kThreeQuarters},
    {64, "M32 48A16 16 0 1 0 16 32Z", kThreeQuarters},
    // Radii that are too small, and an ellipse on its side.
    {64, "M0 32A1 1 0 0 1 64 32A1 1 0 0 1 0 32", 78.5},
    {64, "M32 0A32 16 90 0 1 32 64A32 16 90 0 1 32 0", 39.3},
    // An S after an arc does not reflect it: here it goes straight back.
    {64, "M0 32A32 32 0 0 1 64 32S0 32 0 32", 39.3},
    // Nor does it change what the numbers after it mean, which are another S.
    {64, "M0 32A32 32 0 0 1 64 32S64 64 32 64 0 32 0 32", 39.3 + 40},
  };
  for (const auto& [size, d, percent] : cases) {
    CAPTURE(std::string_view(d));
    CHECK(covered(size, d) == doctest::Approx(percent).epsilon(0.01));
  }
}

TEST_CASE("an SVG loads no file and no font") {
  const std::filesystem::path path =
    std::filesystem::temp_directory_path() / "mimikit_image_test.png";
  const Bytes png = MakeRgbaPng(1, 1, {255, 255, 255, 255});
  std::ofstream(path, std::ios::binary)
    .write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
  const std::string image =
    std::format(R"(<image width="4" height="2" href="{}"/>)", path.string());
  CHECK_FALSE(Drawn(Svg(image)));
  CHECK_FALSE(Drawn(Svg(
    std::format(R"(<g><image width="4" height="2" xlink:href="{}"></image></g>)", path.string()))));
  // Nor is a pipe waited for.
  std::filesystem::remove(path);
  REQUIRE(mkfifo(path.c_str(), 0600) == 0);
  CHECK_FALSE(Drawn(Svg(image)));
  std::filesystem::remove(path);

  CHECK_FALSE(Drawn(Svg(R"(<text x="0" y="2" font-size="2">M</text>)")));
  CHECK(Drawn(Svg(R"(<text>M</text><rect width="4" height="2"/>)")));
}

TEST_CASE("patterns are not drawn, however large") {
  const std::string svg = Svg(
    R"~(<pattern id="p" width="30000" height="30000" patternUnits="userSpaceOnUse">
         <rect width="9" height="9"/></pattern><rect width="4" height="2" fill="url(#p)"/>)~");
  CHECK(DecodeImage(Text(svg), {}).has_value());
}

TEST_CASE("references are followed up to a limit") {
  constexpr std::string_view kRect = R"(<rect width="4" height="2"/>)";
  CHECK(Drawn(Svg(std::format(R"(<defs><g id="r">{}</g></defs><use href="#r"/>)", kRect))));
  // To itself and around: the rest is still drawn.
  CHECK(Drawn(
    Svg(std::format(R"(<g id="a"><use href="#b"/></g><g id="b"><use href="#a"/>{}</g>)", kRect))));

  // Each group holds ten copies of the one before, a billion in all.
  std::string laughs = std::format(R"(<g id="g0">{}</g>)", kRect);
  for (int i = 1; i <= 9; ++i) {
    laughs += std::format(R"(<g id="g{}">)", i);
    for (int copy = 0; copy < 10; ++copy) {
      laughs += std::format(R"(<use href="#g{}"/>)", i - 1);
    }
    laughs += "</g>";
  }
  CHECK_FALSE(DecodeImage(Text(Svg(laughs)), {}).has_value());
}

TEST_CASE("an ordinary SVG with style rules and markers is drawn") {
  CHECK(Drawn(Svg(R"~(<style>.a{clip-path:url(#b)} .b, g > rect.c:first-child{mask:url(#m)}</style>
    <clipPath id="b"><rect width="4" height="2"/></clipPath>
    <mask id="m"><rect width="4" height="2" fill="#fff"/></mask>
    <g class="a"><rect class="b" width="4" height="2"/></g>)~")));
  // The arrow is a path inside the group whose lines end in it.
  CHECK(Drawn(Svg(R"~(<g marker-end="url(#arrow)"><defs><marker id="arrow"><path d="M0 0L1 1"/>
    </marker></defs><path d="M0 0L4 2"/><rect width="4" height="2"/></g>)~")));
}

TEST_CASE("truncated and corrupt SVGs do not crash") {
  const std::string svg = Svg(R"~(<style>.a{fill:url(#f)}</style><defs>
    <linearGradient id="f"><stop offset="0" stop-color="red"/></linearGradient>
    <clipPath id="c"><circle r="3"/></clipPath><mask id="m"><rect width="4" height="2"/></mask>
    <marker id="k" markerWidth="1" markerHeight="1"><path d="M0 0L1 1"/></marker></defs>
    <path class="a" clip-path="url(#c)" mask="url(#m)" marker-end="url(#k)" d="M0 0h4v2z"/>)~");
  for (size_t length = 0; length < svg.size(); ++length) {
    CAPTURE(length);
    CHECK_FALSE(DecodeImage(Text(std::string_view(svg).substr(0, length)), {}).has_value());
  }
  for (size_t at = 0; at < svg.size(); ++at) {
    for (const int flip : {0x01, 0x04, 0x10, 0x80}) {
      std::string broken = svg;
      broken[at] = static_cast<char>(broken[at] ^ flip);
      const auto decoded = DecodeImage(Text(broken), {.size = PixelSize{8, 8}});
      CHECK((decoded.has_value() || !decoded.error().message.empty()));
    }
  }
}

TEST_CASE("only regular files are read") {
  const std::filesystem::path dir =
    std::filesystem::temp_directory_path() / "mimikit_image_test_files";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  std::ofstream(dir / "file", std::ios::binary) << "abc";
  REQUIRE(mkfifo((dir / "fifo").c_str(), 0600) == 0);

  const auto read = ReadImageFile(dir / "file");
  REQUIRE(read.has_value());
  CHECK(read->size() == 3);
  CHECK_FALSE(ReadImageFile(dir / "missing").has_value());
  CHECK_FALSE(ReadImageFile(dir).has_value());
  CHECK_FALSE(ReadImageFile(dir / "fifo").has_value());
  CHECK_FALSE(ReadImageFile("/dev/zero").has_value());
  std::filesystem::remove_all(dir);
}

// The jobs of sources, run by hand.
struct Jobs {
  std::vector<std::unique_ptr<detail::Job>> waiting;
  int started = 0;
  std::vector<std::shared_ptr<const detail::ImageState::Ticket>> tickets;

  // Returns the image if it is there. Until then, holds the ticket.
  std::shared_ptr<const Bitmap> Request(const ImageSource& source,
                                        std::optional<PixelSize> size = std::nullopt,
                                        bool mask = false) {
    auto [bitmap, ticket] = source.state()->Request({.size = size, .mask = mask},
                                                    [this](std::unique_ptr<detail::Job> job) {
                                                      ++started;
                                                      waiting.push_back(std::move(job));
                                                    });
    if (!ticket) {
      tickets.clear();
      return bitmap;
    }
    tickets.push_back(std::move(ticket));
    return nullptr;
  }

  // As WorkerPool does: on another thread, then back on this one.
  void Finish() {
    for (const auto& job : std::exchange(waiting, {})) {
      std::jthread([&job] { job->Run(); }).join();
      job->Finish();
    }
  }
};

ImageSource PngSource(uint32_t side) {
  return ImageSource::Bytes(MakeRgbaPng(side, side, Noise(size_t{side} * side * 4)));
}

TEST_CASE("an image is decoded to fit into a box, or to cover it") {
  const Bytes png = MakeRgbaPng(40, 20, Noise(size_t{40} * 20 * 4));
  const PixelSize box{.width = 10, .height = 10};
  CHECK(Decode(png, {.size = box}).bitmap->size() == PixelSize{10, 5});
  CHECK(Decode(png, {.size = box, .cover = true}).bitmap->size() == PixelSize{20, 10});
  const Bytes svg = Text(Svg(kRedHalf));
  CHECK(Decode(svg, {.size = box}).bitmap->size() == PixelSize{10, 5});
  CHECK(Decode(svg, {.size = box, .cover = true}).bitmap->size() == PixelSize{20, 10});
  CHECK(FittedSize({1000, 10}, PixelSize{1000, 1000}, true) == PixelSize{kMaxImageSide, 164});
}

TEST_CASE("sources are equal when they are copies") {
  const ImageSource source = ImageSource::Bytes("<svg/>");
  // NOLINTNEXTLINE(performance-unnecessary-copy-initialization): the copy is what is tested.
  const ImageSource copy = source;
  CHECK(copy == source);
  CHECK(source != ImageSource::Bytes("<svg/>"));
  CHECK(ImageSource() == ImageSource());
  CHECK(ImageSource().state() == nullptr);
}

TEST_CASE("equal requests of a source start one job, and its end is followed") {
  const ImageSource source = PngSource(40);
  Jobs jobs;
  std::shared_ptr<const Bitmap> first;
  std::shared_ptr<const Bitmap> second;
  int runs = 0;
  const Effect effect([&] {
    ++runs;
    first = jobs.Request(source, PixelSize{10, 10});
  });
  CHECK(jobs.Request(source, PixelSize{10, 10}) == nullptr);
  CHECK(jobs.started == 1);
  CHECK_FALSE(source.state()->natural_size().has_value());

  jobs.Finish();
  CHECK(runs == 2);
  CHECK(source.state()->natural_size() == PixelSize{40, 40});
  CHECK_FALSE(source.state()->failed());
  REQUIRE(first != nullptr);
  CHECK(first->size() == PixelSize{10, 10});
  // Also for a size that is reduced to the same.
  second = jobs.Request(source, PixelSize{8, 8});
  CHECK(second == first);
  CHECK(jobs.started == 1);
}

TEST_CASE("sizes that reduce to the same share a job once the natural size is known") {
  const ImageSource source = PngSource(40);
  Jobs jobs;
  jobs.Request(source);
  jobs.Finish();
  jobs.Request(source, PixelSize{10, 10});
  jobs.Request(source, PixelSize{9, 9});
  CHECK(jobs.started == 2);
  jobs.Request(source, PixelSize{10, 10}, true);
  CHECK(jobs.started == 3);
}

TEST_CASE("a color image is freed with the last that shows it, a mask stays") {
  const ImageSource source = PngSource(4);
  Jobs jobs;
  jobs.Request(source);
  jobs.Request(source, std::nullopt, true);
  jobs.Finish();
  std::shared_ptr<const Bitmap> color = jobs.Request(source);
  std::shared_ptr<const Bitmap> mask = jobs.Request(source, std::nullopt, true);
  REQUIRE(color != nullptr);
  REQUIRE(mask != nullptr);
  const std::weak_ptr weak_color = color;
  const std::weak_ptr weak_mask = mask;
  color.reset();
  mask.reset();
  CHECK(weak_color.expired());
  CHECK_FALSE(weak_mask.expired());
  CHECK(jobs.Request(source) == nullptr);
  CHECK(jobs.started == 3);
}

TEST_CASE("only the size of an image is read, also of one with broken pixels") {
  Bytes png = MakeRgbaPng(40, 20, Noise(size_t{40} * 20 * 4));
  png.resize(png.size() / 2);
  CHECK_FALSE(DecodeImage(png, {}).has_value());
  for (const Bytes& data : {png, Text(Svg(kRedHalf))}) {
    const DecodedImage image = Decode(data, {.measure = true});
    CHECK(image.bitmap == nullptr);
    CHECK(image.natural_size.width == 2 * image.natural_size.height);
  }
}

TEST_CASE("a late image that nobody waits for does not replace the one that is shown") {
  const ImageSource source = PngSource(4);
  Jobs jobs;
  jobs.Request(source);
  const std::unique_ptr<detail::Job> late = std::move(jobs.waiting.front());
  jobs.waiting.clear();
  late->Run();
  jobs.tickets.clear();
  jobs.Request(source);
  jobs.Finish();
  const std::shared_ptr<const Bitmap> shown = jobs.Request(source);
  REQUIRE(shown != nullptr);
  late->Finish();
  CHECK(jobs.Request(source) == shown);
  CHECK(jobs.started == 2);
}

TEST_CASE("a job that nobody waits for any more is not run") {
  const ImageSource source = ImageSource::File("/nonexistent/image.png");
  Jobs jobs;
  jobs.Request(source);
  jobs.tickets.clear();
  // Asked for again before the first job came to its turn.
  jobs.Request(source);
  CHECK(jobs.started == 2);
  jobs.tickets.clear();
  jobs.Finish();
  CHECK_FALSE(source.state()->failed());
  jobs.Request(source);
  CHECK(jobs.started == 3);
  jobs.Finish();
  CHECK(source.state()->failed());
}

TEST_CASE("a color image that arrived lives as long as its ticket, and stands in for other sizes") {
  const ImageSource source = PngSource(40);
  Jobs jobs;
  jobs.Request(source);
  jobs.Finish();
  REQUIRE(jobs.tickets.size() == 1);
  const std::weak_ptr<const Bitmap> large = jobs.tickets.front()->bitmap;
  const auto ignore = [](std::unique_ptr<detail::Job> /*job*/) {};
  detail::ImageState::Answer answer = source.state()->Request({.size = PixelSize{10, 10}}, ignore);
  CHECK(answer.ticket != nullptr);
  CHECK(answer.bitmap == large.lock());
  jobs.tickets.clear();
  CHECK_FALSE(large.expired());
  answer = {};
  CHECK(large.expired());
}

TEST_CASE("a failure is remembered") {
  const ImageSource source = ImageSource::File("/nonexistent/image.png");
  Jobs jobs;
  CHECK(jobs.Request(source) == nullptr);
  jobs.Finish();
  CHECK(source.state()->failed());
  CHECK(jobs.Request(source) == nullptr);
  CHECK(jobs.Request(source, PixelSize{1, 1}, true) == nullptr);
  CHECK(jobs.started == 1);
}

TEST_CASE("a source may go before its job is finished") {
  Jobs jobs;
  jobs.Request(ImageSource::Bytes(Svg(kRedHalf)));
  jobs.Request(PngSource(4));
  jobs.Finish();
  CHECK(jobs.started == 2);
  // Or the job before it has run.
  jobs.Request(PngSource(4));
  jobs.waiting.clear();
}

TEST_CASE("an SVG source is drawn again for another size") {
  const ImageSource source = ImageSource::Bytes(Svg(kRedHalf));
  Jobs jobs;
  jobs.Request(source, PixelSize{8, 8});
  jobs.Finish();
  const std::shared_ptr<const Bitmap> small = jobs.Request(source, PixelSize{8, 8});
  REQUIRE(small != nullptr);
  CHECK(small->size() == PixelSize{8, 4});
  CHECK(jobs.Request(source, PixelSize{80, 80}) == nullptr);
  jobs.Finish();
  CHECK(jobs.Request(source, PixelSize{80, 80})->size() == PixelSize{80, 40});
  CHECK(jobs.started == 2);
}

}  // namespace
}  // namespace mimikit
