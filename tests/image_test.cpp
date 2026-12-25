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
  // plutovg never got through any of these, which took all memory.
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
  CHECK(Drawn(Svg(R"(<defs><rect id="r" width="4" height="2"/></defs><use href="#r"/>)")));

  // To itself, around, and into what holds it.
  for (const char* content :
       {R"(<use id="a" href="#a"/>)",
        R"(<g id="a"><use xlink:href="#b"/></g><g id="b"><use href="&#35;a"/></g>)",
        R"(<g id="a"><use href="#a"/></g>)",
        // Entities that lunasvg reads as the same id.
        R"(<g id="&#233;"><use href="#é"/></g>)", R"(<g id="a"><use href="#a&nbsp;b"/></g>)"}) {
    CAPTURE(content);
    CHECK_FALSE(DecodeImage(Text(Svg(content)), {}).has_value());
  }

  // Each group holds ten copies of the one before, a billion in all.
  std::string laughs = R"(<g id="g0"><rect width="1" height="1"/></g>)";
  for (int i = 1; i <= 9; ++i) {
    laughs += std::format(R"(<g id="g{}">)", i);
    for (int copy = 0; copy < 10; ++copy) {
      laughs += std::format(R"(<use href="#g{}"/>)", i - 1);
    }
    laughs += "</g>";
  }
  CHECK_FALSE(DecodeImage(Text(Svg(laughs)), {}).has_value());

  // A long chain, and deep nesting, closed or not.
  std::string chain = R"(<g id="c0"/>)";
  for (int i = 1; i <= 1000; ++i) {
    chain += std::format(R"(<g id="c{}"><use href="#c{}"/></g>)", i, i - 1);
  }
  CHECK_FALSE(DecodeImage(Text(Svg(chain)), {}).has_value());
  std::string deep;
  for (int i = 0; i < 100000; ++i) {
    deep += "<g>";
  }
  CHECK_FALSE(DecodeImage(Text(Svg(deep)), {}).has_value());
  for (int i = 0; i < 100000; ++i) {
    deep += "</g>";
  }
  CHECK_FALSE(DecodeImage(Text(Svg(deep)), {}).has_value());
}

TEST_CASE("references of style rules are followed up to the same limits") {
  // Masks in a chain, each `depth` elements deep, linked by a rule for each.
  const auto masks = [](int count, int depth) {
    std::string css = "<style>";
    std::string content;
    for (int i = 0; i < count; ++i) {
      css += std::format("#r{}{{mask:url(#m{})}}", i, i + 1);
      content += std::format(R"(<mask id="m{}">)", i);
      for (int j = 0; j < depth; ++j) {
        content += "<g>";
      }
      content += std::format(R"(<rect id="r{}" width="4" height="2"/>)", i);
      for (int j = 0; j < depth; ++j) {
        content += "</g>";
      }
      content += "</mask>";
    }
    return Svg(css + "</style>" + content + R"~(<rect width="4" height="2" mask="url(#m0)"/>)~");
  };
  CHECK(DecodeImage(Text(masks(1, 200)), {}).has_value());
  CHECK_FALSE(DecodeImage(Text(masks(2, 200)), {}).has_value());

  // Markers at every vertex of markers, nine times over, however they are set.
  const auto markers = [](std::string_view style, std::string_view before, std::string_view after) {
    std::string css = "<style>";
    std::string content;
    for (int i = 0; i < 9; ++i) {
      css += std::format("#p{}{{marker-mid:url(#m{})}}", i, i + 1);
      content += std::format(
        R"(<marker id="m{}">{}<path id="p{}" d="M0 0L1 1L2 2L3 3L4 4L5 5L6 6L7 7L8 8L9 9"/>{}</marker>)",
        i, before, i, after);
    }
    content += R"(<marker id="m9"><path d="M0 0L1 1"/></marker>)";
    content += R"~(<path d="M0 0L4 4L5 5" marker-mid="url(#m0)"/>)~";
    return Svg((style.empty() ? css + "</style>" : std::string(style)) + content);
  };
  CHECK_FALSE(DecodeImage(Text(markers("", "", "")), {}).has_value());
}

TEST_CASE("markers that are inherited or drawn by a copy are counted") {
  // Each marker holds what draws the one before at every vertex, in a way of `shape`.
  const auto markers = [](std::string_view shape) {
    std::string content = R"(<marker id="m0"><path d="M0 0L1 1"/></marker>)";
    for (int i = 1; i <= 7; ++i) {
      const int last = i - 1;
      content += std::format(R"(<marker id="m{}">{}</marker>)", i,
                             std::vformat(shape, std::make_format_args(last)));
    }
    return Svg(content + R"~(<path d="M0 0L4 4L5 5" marker-mid="url(#m7)"/>)~");
  };
  constexpr std::string_view kPath = "M0 0L1 1L2 2L3 3L4 4L5 5L6 6L7 7L8 8L9 9";
  for (const std::string& shape :
       {std::format(R"~(<g marker-mid="url(#m{{}})"><path d="{}"/></g>)~", kPath),
        std::format(R"~(<g style="marker-mid: url(#m{{}})"><path d="{}"/></g>)~", kPath),
        std::format(
          R"~(<defs><path id="p" d="{}"/></defs><use href="#p" marker-mid="url(#m{{}})"/>)~",
          kPath)}) {
    CAPTURE(shape);
    CHECK_FALSE(DecodeImage(Text(markers(shape)), {}).has_value());
  }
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

TEST_CASE("references are read as lunasvg reads them") {
  // A mask of four layers, used within four: one too many, if the reference to it is followed.
  const auto masked = [](std::string_view id, std::string_view use) {
    const std::string_view open =
      R"(<g opacity=".9"><g opacity=".9"><g opacity=".9"><g opacity=".9">)";
    constexpr std::string_view kClose = "</g></g></g></g>";
    return Svg(std::format(R"(<mask id="{}">{}<rect width="4" height="2"/>{}</mask>{}{}{})", id,
                           open, kClose, open, use, kClose));
  };
  CHECK(DecodeImage(Text(masked("m", R"(<rect width="4" height="2"/>)")), {}).has_value());
  struct Case {
    const char* id;
    const char* use;
  };
  const Case cases[] = {
    {"a'b", R"~(<rect mask="url(#a'b)"/>)~"},
    {"a)", R"~(<rect mask="url('#a)')"/>)~"},
    {"m", R"~(<rect style="ma/**/sk: url(#m)"/>)~"},
    {"m", R"~(<style>@import "x"; [fill="{"] {mask:url(#m)}</style><rect/>)~"},
    {"m", R"~(<style>re/**/ct{mask :url("#m")!important}</style><rect/>)~"},
    {"m", R"~(<style>.a{mask:</style><style>url(#m)}</style><rect class="x a"/>)~"}};
  for (const auto& [id, use] : cases) {
    CAPTURE(std::string_view(use));
    CHECK_FALSE(DecodeImage(Text(masked(id, use)), {}).has_value());
  }
}

TEST_CASE("a marker, mask or clip path within itself is drawn once, as lunasvg does") {
  constexpr std::string_view kRect = R"(<rect width="4" height="2" fill="#fff"/>)";
  constexpr std::string_view kArrow =
    R"(<marker id="k" markerWidth="4" markerHeight="4"><path d="M0 0h2v2z"/></marker>)";
  const std::string line = R"(<path d="M0 0L2 1L4 2" stroke="red"/>)";
  const std::string cases[] = {
    // Rules that also match what is in what they point to.
    std::format("<style>path{{marker-end:url(#k)}}</style>{}{}", kArrow, line),
    std::format("<style>*{{marker-mid:url(#k)}}</style>{}{}", kArrow, line),
    std::format(R"~(<style>*{{clip-path:url(#c)}}</style><clipPath id="c">{}</clipPath>{})~", kRect,
                kRect),
    std::format(R"~(<style>*{{mask:url(#m)}}</style><mask id="m">{}</mask>{})~", kRect, kRect),
    std::format(R"~(<style>.a{{marker-end:url(#k)}}</style><marker id="k">
                    <path class="a" d="M0 0h2v2z"/></marker><path class="a" d="M0 0L2 1"/>)~"),
    // Attributes, straight back and around.
    std::format(R"~(<mask id="m"><rect width="4" height="2" fill="#fff" mask="url(#m)"/></mask>
                    <rect width="4" height="2" mask="url(#m)"/>)~"),
    std::format(R"~(<mask id="m" mask="url(#n)">{0}</mask><mask id="n" mask="url(#m)">{0}</mask>
                    <rect width="4" height="2" mask="url(#m)"/>)~",
                kRect),
    std::format(R"~(<clipPath id="c" clip-path="url(#d)">{0}</clipPath>
                    <clipPath id="d"><rect width="4" height="2" clip-path="url(#c)"/></clipPath>
                    <rect width="4" height="2" clip-path="url(#c)"/>)~",
                kRect),
    std::format(R"~(<marker id="k"><path d="M0 0L2 2" stroke="red" marker-end="url(#l)"/></marker>
                    <marker id="l"><path d="M0 0h2v2z" marker-end="url(#k)"/></marker>
                    <path d="M0 0L2 1" marker-end="url(#k)"/>)~"),
    // A copy of what is in a marker draws that marker.
    std::format(R"~(<marker id="k"><path id="p" d="M0 0h2v2z" marker-end="url(#k)"/></marker>
                    <use href="#p"/>)~"),
    // lunasvg takes a clip path only from a clipPath.
    R"~(<g id="a"><rect width="4" height="2" clip-path="url(#a)"/></g>)~"};
  for (const std::string& content : cases) {
    CAPTURE(content);
    CHECK(Drawn(Svg(content)));
  }
}

TEST_CASE("masks that all use one another are too large once drawn") {
  // lunasvg draws each of them once on every way to it, and there are 9! ways.
  std::string content;
  for (int i = 0; i < 9; ++i) {
    content += std::format(R"(<mask id="m{}">)", i);
    for (int to = 0; to < 9; ++to) {
      content += std::format(R"~(<rect width="4" height="2" mask="url(#m{})"/>)~", to);
    }
    content += "</mask>";
  }
  content += R"~(<rect width="4" height="2" mask="url(#m0)"/>)~";
  CHECK_FALSE(DecodeImage(Text(Svg(content)), {}).has_value());
}

// `count` groups with `attributes`, one inside the other.
std::string Groups(int count, std::string_view attributes) {
  std::string content;
  for (int i = 0; i < count; ++i) {
    content += std::format("<g {}>", attributes);
  }
  content += R"(<rect width="4" height="2"/>)";
  for (int i = 0; i < count; ++i) {
    content += "</g>";
  }
  return content;
}

bool Refused(const std::string& svg) { return !DecodeImage(Text(svg), {}).has_value(); }

TEST_CASE("what comes before the root of an SVG does not hide it from the limits") {
  const std::string layers = Svg(Groups(30, R"(opacity=".9")"));
  CHECK(Refused(layers));
  CHECK(Refused("<x/>" + layers));
  CHECK(Refused("<g/>" + layers));
  CHECK(Refused(Svg("") + layers));
  CHECK(Refused(Svg("") + "<x/>"));
  // A ']' outside brackets is nothing to lunasvg, so the DOCTYPE ends at the first '>'.
  CHECK(Refused("<!DOCTYPE svg ][ > <!-- ]>" + layers));
  CHECK(Refused("<!DOCTYPE svg ][ > <!-- ]>" + Svg(R"(<style>a/*</style><desc a="--> <svg>"/>)")));
  CHECK(Refused("<!ELEMENT svg>" + Svg("")));
  CHECK_FALSE(Refused(R"(<!DOCTYPE svg [<!ENTITY a ">">]>)" + Svg("")));
}

TEST_CASE("a style that lunasvg skips does not change the rules after it") {
  const std::string rule = "<style>.a{opacity:.9}</style>" + Groups(30, R"(class="a")");
  for (const char* skipped :
       {"<x><style>'</style></x>", "<x><style>x{</style></x>", "<text><style>'</style></text>",
        "<image><style>x{</style></image>", "<pattern><style>x{</style></pattern>"}) {
    CAPTURE(std::string_view(skipped));
    CHECK(Refused(Svg(skipped + rule)));
  }
  // Nor is anything else in it there: here an id that would refer to itself, and a layer.
  CHECK(Drawn(Svg(R"(<x><g id="a"/></x><g id="a"><rect width="4" height="2"/></g>)")));
  CHECK_FALSE(Refused(Svg("<text>" + Groups(30, R"(opacity=".9")") + "</text>")));
}

TEST_CASE("only tags are renamed, not what looks like one") {
  // Renamed, the value would name the mask, which hides all.
  CHECK(Drawn(Svg(R"~(<mask id="&lt;_ext"/><rect width="4" height="2" mask="url(#<text)"/>)~")));
}

// Groups that each hold a <use> of the one before. lunasvg adds a copy to a <use> each time that it
// builds it, also when it is within a copy, so what they hold grows 3 to 4 times with each.
std::string UseChain(int links, std::string_view first) {
  std::string chain = std::format(R"(<g id="u0">{}</g>)", first);
  for (int i = 1; i <= links; ++i) {
    chain += std::format(R"(<g id="u{}"><use href="#u{}"/></g>)", i, i - 1);
  }
  return chain;
}

TEST_CASE("the copies of a <use> within a copy are counted as lunasvg makes them") {
  constexpr std::string_view kRect = R"(<rect width="1" height="1"/>)";
  CHECK_FALSE(Refused(Svg(UseChain(10, kRect))));
  CHECK(Refused(Svg(UseChain(13, kRect))));

  // The marker is drawn by each copy of the line, about 2000 with 8 links.
  std::string marker = R"(<marker id="m">)";
  for (int i = 0; i < 200; ++i) {
    marker += "<g/>";
  }
  marker += "</marker>";
  constexpr std::string_view kLine = R"~(<line x2="1" marker-end="url(#m)"/>)~";
  CHECK_FALSE(Refused(Svg(marker + UseChain(4, kLine))));
  CHECK(Refused(Svg(marker + UseChain(9, kLine))));
}

std::string Repeat(int count, std::string_view content) {
  std::string out;
  for (int i = 0; i < count; ++i) {
    out += content;
  }
  return out;
}

TEST_CASE("what lunasvg copies for each element is limited") {
  // 100 kB of a path, and of a list of dashes.
  const std::string path = "M0 0" + Repeat(25000, "L1 1");
  const std::string dashes = "1" + Repeat(50000, " 1");

  const std::string defs = std::format(R"(<defs><path id="p" d="{}"/></defs>)", path);
  CHECK_FALSE(Refused(Svg(defs + Repeat(2, R"(<use href="#p"/>)"))));
  CHECK(Refused(Svg(defs + Repeat(1000, R"(<use href="#p"/>)"))));

  const std::string rects = Repeat(1000, R"(<rect width="1" height="1"/>)");
  for (const std::string& content :
       {std::format("<style>rect{{stroke-dasharray:{}}}</style>{}", dashes, rects),
        std::format(R"(<g stroke="red" stroke-dasharray="{}">{}</g>)", dashes, rects),
        std::format(R"(<g style="stroke:red;stroke-dasharray:{}">{}</g>)", dashes, rects),
        std::format(R"(<defs><g id="g">{}</g></defs><use href="#g" stroke-dasharray="{}"/>)", rects,
                    dashes),
        // 2 MB of a name, kept once for each of 200 levels.
        std::format(R"(<g font-family="{}">{}<g/>{})", Repeat(20, path), Repeat(200, "<g>"),
                    Repeat(201, "</g>"))}) {
    CAPTURE(content.substr(0, 60));
    CHECK(Refused(Svg(content)));
  }
  CHECK(Drawn(Svg(R"(<g stroke="red" stroke-dasharray="1 1">)" + rects + "</g>")));

  // 100 kB of long numbers, which take far less than the worst path of that length.
  const std::string numbers =
    std::format(R"(<path id="n" d="M0 0L{}"/>)", Repeat(5600, "1.234567890123456 "));
  CHECK_FALSE(Refused(Svg("<defs>" + numbers + Repeat(500, R"(<use href="#n"/>)") + "</defs>")));
  // 160 MB of copies, and a name of 100 kB that 3000 elements have, but that they do not keep.
  CHECK_FALSE(Refused(Svg(defs + "<defs>" + Repeat(200, R"(<use href="#p"/>)") + "</defs>")));
  CHECK_FALSE(Refused(
    Svg(std::format(R"(<defs><g font-family="{}">{}</g></defs>)", path, Repeat(3, rects)))));
}

TEST_CASE("arcs count for the curves that they become") {
  const std::string arcs =
    std::format(R"(<path id="p" d="M0 0A{}"/>)", Repeat(2000, "9 8 7 101 1 9 8 7 100 0 "));
  const auto copies = [&](int count) {
    return Svg("<defs>" + arcs + Repeat(count, R"(<use href="#p"/>)") + "</defs>");
  };
  CHECK_FALSE(Refused(copies(10)));
  CHECK(Refused(copies(600)));
  // 24 MB of them, which would become about 400 MB.
  CHECK(Refused(
    Svg(std::format(R"(<path d="M0 0A{}"/>)", Repeat(1000000, "9 8 7 101 1 9 8 7 100 0 ")))));
}

TEST_CASE("style sheets may have many rules for many elements") {
  // 100 classes of a selector and 100 of each element are compared, 20 million in all.
  std::string selector;
  std::string classes;
  for (int i = 0; i < 100; ++i) {
    selector += std::format(".s{}", i);
    classes += std::format("e{} ", i);
  }
  CHECK_FALSE(Refused(Svg(std::format(R"(<style>{}{{fill:red}}</style><defs>{}</defs>)", selector,
                                      Repeat(2000, std::format(R"(<g class="{}"/>)", classes))))));
}

TEST_CASE("only what lunasvg copies counts, not what the document holds or draws again") {
  const std::string mib(size_t{1} << 20, 'x');
  const auto rect = [&](std::string_view id) {
    return std::format(R"(<rect id="{}" width="1" height="1" class="{}"/>)", id, mib);
  };
  // 254 MiB of copies, beside 3 MiB that the document holds itself.
  CHECK_FALSE(Refused(Svg("<defs>" + rect("p") + Repeat(254, R"(<use href="#p"/>)") +
                          std::format(R"(<g class="{}"/></defs>)", Repeat(2, mib)))));
  // A clip path is drawn for each element that it clips, but not copied.
  CHECK_FALSE(Refused(Svg(R"(<clipPath id="c">)" + rect("r") + "</clipPath>" +
                          Repeat(260, R"~(<rect width="1" height="1" clip-path="url(#c)"/>)~"))));
}

TEST_CASE("gradients that take long to paint with are limited") {
  const auto chain = [](int links) {
    std::string gradients;
    for (int i = 0; i < links; ++i) {
      gradients += std::format(R"(<linearGradient id="g{}" href="#g{}"/>)", i, i + 1);
    }
    return gradients + std::format(R"(<linearGradient id="g{}"><stop/></linearGradient>)", links);
  };
  const auto stops = [](int count) {
    return R"(<linearGradient id="g0">)" + Repeat(count, "<stop/>") + "</linearGradient>";
  };
  const std::string filled = Repeat(3000, R"~(<rect width="4" height="2" fill="url(#g0)"/>)~");
  CHECK(Refused(Svg(chain(2000) + filled)));
  CHECK(Refused(Svg(stops(2000) + filled)));
  CHECK_FALSE(Refused(Svg(chain(3) + filled)));
  // 100 stops for each of 3000 shapes.
  CHECK_FALSE(Refused(Svg(stops(100) + "<defs>" + filled + "</defs>")));
  // Around, as lunasvg takes it: once.
  CHECK(Drawn(Svg(R"~(<linearGradient id="a" href="#b"/><linearGradient id="b" href="#a">)~"
                  R"(<stop stop-color="red"/></linearGradient>)" +
                  Repeat(2000, R"~(<rect width="4" height="2" fill="url(#a)"/>)~"))));
}

TEST_CASE("an empty id of what applies to every element is an error") {
  // lunasvg takes an element with such an id wherever nothing is named.
  for (const char* tag : {"mask", "clipPath", "marker", "linearGradient", "radialGradient"}) {
    for (const char* id : {"", "&#0;", "&bad;x"}) {
      CAPTURE(std::string_view(tag));
      CAPTURE(std::string_view(id));
      CHECK(Refused(Svg(std::format(R"(<{0} id="{1}"/><rect width="4" height="2"/>)", tag, id))));
    }
  }
  CHECK(Drawn(Svg(R"(<g id=""><rect width="4" height="2"/></g>)")));
}

TEST_CASE("a <tspan> is not drawn, so it makes no mask of a clip path") {
  const std::string clip = R"(<clipPath id="c"><tspan><rect width="4" height="2"/></tspan>)"
                           R"(<rect width="4" height="2"/></clipPath>)";
  CHECK(Drawn(Svg(clip + Groups(30, R"~(clip-path="url(#c)")~"))));
  // Hidden, it copies and holds nothing.
  CHECK_FALSE(Refused(Svg("<tspan>" + Groups(30, R"(opacity=".9")") + "</tspan>")));
}

TEST_CASE("the style sheet of an SVG is read rule by rule as lunasvg reads it") {
  const std::string groups = Groups(30, R"(class="a")");
  for (const char* css : {".a{fill:red!importantopacity:.9}", ".a{fill:red !important opacity:.9}",
                          "@media x{.b{}} .a{opacity:.9}", "g.a:not(.b) , rect{opacity : .9 ;}",
                          // lunasvg takes "a" for "g".
                          "a{opacity:.9}"}) {
    CAPTURE(std::string_view(css));
    CHECK(Refused(Svg(std::format("<style>{}</style>{}", css, groups))));
  }
  // lunasvg stops at what it cannot read, so no rule after that is there.
  for (const char* css : {".b{} .a{opacity:.9}", ".1{x:y} .a{opacity:.9}",
                          ".b{x:'}'} .a{opacity:.9}", "g::x{x:y} .a{opacity:.9}"}) {
    CAPTURE(std::string_view(css));
    CHECK(Drawn(Svg(std::format("<style>{}</style>{}", css, groups))));
  }
}

TEST_CASE("style sheets that lunasvg cannot take are an error") {
  // It never gets through these two pseudo classes.
  CHECK(Refused(Svg("<style>rect:first-of-type{fill:red}</style><g/><rect/>")));
  CHECK(Refused(Svg("<style>g:not(:last-of-type){fill:red}</style><g/><rect/>")));
  // It reads one selector inside another, as deep as they go.
  std::string nested = "<style>";
  for (int i = 0; i < 100'000; ++i) {
    nested += ":not(";
  }
  CHECK(Refused(Svg(nested + "</style>")));
  // It copies the declarations of a rule for each of its selectors.
  std::string copies = "<style>a";
  for (int i = 0; i < 2000; ++i) {
    copies += ",a";
  }
  copies += '{';
  for (int i = 0; i < 2000; ++i) {
    copies += "fill:red;";
  }
  CHECK(Refused(Svg(copies + "}</style>")));
}

TEST_CASE("an opacity with an exponent counts as one below 1") {
  // lunasvg gets a little less than 1 out of this.
  CHECK(Refused(Svg(Groups(30, R"(opacity="10000000000000e-13")"))));
  CHECK(Refused(Svg(Groups(30, R"(style="opacity:10000000000000e-13")"))));
  CHECK(Refused(Svg(Groups(30, R"(opacity="0.99999999999999999999")"))));
  CHECK_FALSE(Refused(Svg(Groups(30, R"(opacity="01.5")"))));
}

TEST_CASE("fill and stroke only take what paints") {
  CHECK(Drawn(Svg(R"~(<g id="a"><rect width="4" height="2" fill="url(#a) red"/></g>)~")));
  CHECK(Drawn(Svg(R"~(<a id="a" href="#a"><rect width="4" height="2" stroke="url(#a)"/></a>)~")));
}

TEST_CASE("style rules that take too long to apply are an error") {
  // Each of 70 elements with 1000 classes is compared with 1000 classes, more than 67 million in
  // all.
  std::string content = "<style>";
  std::string classes;
  for (int i = 0; i < 1000; ++i) {
    content += ".a";
    classes += "b ";
  }
  content += "{mask:url(#m)}</style>";
  for (int i = 0; i < 70; ++i) {
    content += std::format(R"(<g class="{}"/>)", classes);
  }
  CHECK_FALSE(DecodeImage(Text(Svg(content)), {}).has_value());
}

TEST_CASE("transparent and masked elements nest only so far") {
  // `count` groups with `attributes`, one inside the other.
  const auto groups = [](int count, std::string_view attributes) {
    std::string content;
    for (int i = 0; i < count; ++i) {
      content += std::format("<g {}>", attributes);
    }
    content += R"(<rect width="4" height="2"/>)";
    for (int i = 0; i < count; ++i) {
      content += "</g>";
    }
    return content;
  };
  const std::string shapes =
    R"(<clipPath id="one"><rect width="4" height="2"/></clipPath>
       <clipPath id="two"><rect width="4" height="2"/><rect width="1" height="1"/></clipPath>
       <mask id="m"><rect width="4" height="2" fill="#fff"/></mask>)";
  for (const char* attributes :
       {R"(opacity="0.9")", R"(opacity="90%")", R"(style="opacity: .9")", R"(class="a")",
        R"~(mask="url(#m)")~", R"~(clip-path="url(#two)")~"}) {
    CAPTURE(std::string_view(attributes));
    const std::string style = "<style>.a{opacity:0.5}</style>" + shapes;
    CHECK(DecodeImage(Text(Svg(style + groups(8, attributes))), {}).has_value());
    CHECK_FALSE(DecodeImage(Text(Svg(style + groups(9, attributes))), {}).has_value());
  }
  // What draws no layer may nest as deep as anything.
  for (const char* attributes :
       {R"(opacity="1")", R"(opacity="100%")", R"(style="opacity:1;fill-opacity:.5")",
        R"(stroke-opacity="0.5")", R"~(clip-path="url(#one)")~"}) {
    CAPTURE(std::string_view(attributes));
    CHECK(Drawn(Svg(shapes + groups(40, attributes))));
  }
  // Masks that mask one another, through references.
  std::string masks;
  for (int i = 0; i < 9; ++i) {
    masks += std::format(R"~(<mask id="m{}"><rect width="4" height="2" mask="url(#m{})"/></mask>)~",
                         i, i + 1);
  }
  masks += R"~(<mask id="m9"><rect width="4" height="2"/></mask><rect width="4" height="2"
               mask="url(#m0)"/>)~";
  CHECK_FALSE(DecodeImage(Text(Svg(masks)), {}).has_value());
}

TEST_CASE("an SVG with many references that do not end is read in little memory") {
  std::string paint;
  while (paint.size() < 1'000'000) {
    paint += "url(#";
  }
  CHECK(DecodeImage(Text(Svg(std::format(R"(<rect fill="{}"/>)", paint))), {}).has_value());
}

TEST_CASE("an unterminated CSS comment is an error, not a loop") {
  for (const char* content :
       {"<style>a/*</style>", "<style><![CDATA[a/*]]></style>", "<style><!--a/*--></style>",
        "<style>a&#47;*</style>", R"(<g style="a/*"/>)"}) {
    CAPTURE(content);
    CHECK_FALSE(DecodeImage(Text(Svg(content)), {}).has_value());
  }
  CHECK(Drawn(Svg("<style>/* a */ rect { fill: black }</style><rect width='4' height='2'/>")));
}

TEST_CASE("CSS comments that take too long to remove are an error") {
  const auto style = [](size_t comments) {
    std::string css = "<style>";
    for (size_t i = 0; i < comments; ++i) {
      css += "/**/";
    }
    return Text(Svg(css + "</style>"));
  };
  CHECK(DecodeImage(style(1000), {}).has_value());
  CHECK_FALSE(DecodeImage(style(100000), {}).has_value());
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
