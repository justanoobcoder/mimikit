#include <sys/stat.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include <doctest/doctest.h>
#include <png.h>
#include <turbojpeg.h>

#include "core/pixel_size.hpp"
#include "image/decoder.hpp"
#include "scene/bitmap.hpp"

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

// A JPEG of an image of one color.
Bytes MakeJpeg(int width, int height, std::array<uint8_t, 3> color) {
  Pixels pixels;
  for (int i = 0; i < width * height; ++i) {
    pixels.insert(pixels.end(), color.begin(), color.end());
  }
  const std::unique_ptr<void, decltype(&tj3Destroy)> handle(tj3Init(TJINIT_COMPRESS), &tj3Destroy);
  tj3Set(handle.get(), TJPARAM_QUALITY, 100);
  tj3Set(handle.get(), TJPARAM_SUBSAMP, TJSAMP_444);
  unsigned char* data = nullptr;
  size_t size = 0;
  REQUIRE(tj3Compress8(handle.get(), pixels.data(), width, 0, height, TJPF_RGB, &data, &size) == 0);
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

TEST_CASE("unknown data is an error") {
  CHECK_FALSE(DecodeImage({}, {}).has_value());
  CHECK_FALSE(DecodeImage(Bytes(100), {}).has_value());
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

}  // namespace
}  // namespace mimikit
