#include "image/decoder.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <system_error>
#include <utility>

#include <png.h>
#include <turbojpeg.h>

#include "image/fail.hpp"
#include "image/svg_decoder.hpp"

namespace mimikit {
namespace {

// Pixels on their way to a Bitmap.
struct Raster {
  std::vector<uint8_t> pixels{};
  PixelSize size{};
};

bool StartsWith(std::span<const std::byte> data, std::span<const uint8_t> prefix) {
  return data.size() >= prefix.size() &&
         std::memcmp(data.data(), prefix.data(), prefix.size()) == 0;
}

std::expected<void, Error> CheckSize(uint32_t width, uint32_t height) {
  if (width == 0 || height == 0 || width > kMaxImageSide || height > kMaxImageSide ||
      uint64_t{width} * height > kMaxImagePixels) {
    return Fail(std::format("image size {}x{} is not supported", width, height));
  }
  return {};
}

// Turns straight RGBA into premultiplied RGBA, or keeps only the alpha, in place.
void Finish(std::vector<uint8_t>& pixels, bool mask) {
  for (size_t at = 0; at < pixels.size(); at += 4) {
    const uint32_t alpha = pixels[at + 3];
    if (mask) {
      pixels[at / 4] = static_cast<uint8_t>(alpha);
      continue;
    }
    for (size_t channel = 0; channel < 3; ++channel) {
      pixels[at + channel] = static_cast<uint8_t>((pixels[at + channel] * alpha + 127) / 255);
    }
  }
  if (mask) {
    pixels.resize(pixels.size() / 4);
    pixels.shrink_to_fit();
  }
}

// Averages squares of four pixels. An odd last column or row is averaged with itself.
Raster Halve(const Raster& from, size_t channels) {
  const size_t width = from.size.width;
  const size_t height = from.size.height;
  Raster to{.size = {.width = (from.size.width + 1) / 2, .height = (from.size.height + 1) / 2}};
  to.pixels.resize(size_t{to.size.width} * to.size.height * channels);
  size_t out = 0;
  for (size_t y = 0; y < to.size.height; ++y) {
    const size_t top = 2 * y * width;
    const size_t bottom = std::min((2 * y) + 1, height - 1) * width;
    for (size_t x = 0; x < to.size.width; ++x) {
      const size_t left = 2 * x;
      const size_t right = std::min((2 * x) + 1, width - 1);
      for (size_t channel = 0; channel < channels; ++channel) {
        const auto at = [&](size_t pixel) -> uint32_t {
          return from.pixels[(pixel * channels) + channel];
        };
        to.pixels[out++] = static_cast<uint8_t>(
          (at(top + left) + at(top + right) + at(bottom + left) + at(bottom + right) + 2) / 4);
      }
    }
  }
  return to;
}

// Halves premultiplied (or mask) pixels until they have the `target` size.
Raster Reduce(Raster raster, PixelSize target, bool mask) {
  while (raster.size != target) {
    raster = Halve(raster, mask ? 1 : 4);
  }
  return raster;
}

std::shared_ptr<const Bitmap> ToBitmap(Raster raster, bool mask) {
  return std::make_shared<const Bitmap>(
    raster.size, mask ? BitmapFormat::kMask : BitmapFormat::kRgba, std::move(raster.pixels));
}

std::expected<DecodedImage, Error> DecodePng(std::span<const std::byte> data,
                                             const DecodeRequest& request) {
  png_image image{};
  image.version = PNG_IMAGE_VERSION;
  // Frees the image itself when it fails, as png_image_finish_read does.
  if (png_image_begin_read_from_memory(&image, data.data(), data.size()) == 0) {
    return Fail(std::format("PNG: {}", image.message));
  }
  if (const auto checked = CheckSize(image.width, image.height); !checked) {
    png_image_free(&image);
    return std::unexpected(checked.error());
  }
  if (request.measure) {
    const PixelSize natural{.width = image.width, .height = image.height};
    png_image_free(&image);
    return DecodedImage{.natural_size = natural};
  }
  image.format = PNG_FORMAT_RGBA;
  // 16 bits without a gamma are sRGB, as everything else reads them, not linear.
  image.flags |= PNG_IMAGE_FLAG_16BIT_sRGB;
  Raster raster{.pixels = std::vector<uint8_t>(PNG_IMAGE_SIZE(image)),
                .size = {.width = image.width, .height = image.height}};
  if (png_image_finish_read(&image, nullptr, raster.pixels.data(), 0, nullptr) == 0) {
    return Fail(std::format("PNG: {}", image.message));
  }
  Finish(raster.pixels, request.mask);
  const PixelSize natural = raster.size;
  raster = Reduce(std::move(raster), DecodedSize(natural, request, false), request.mask);
  return DecodedImage{.bitmap = ToBitmap(std::move(raster), request.mask), .natural_size = natural};
}

// The orientation tag of the EXIF data of a JPEG, from 1 to 8; 1 if there is none.
int ExifOrientation(std::span<const std::byte> data) {
  const auto byte = [data](size_t at) -> uint32_t {
    return at < data.size() ? std::to_integer<uint32_t>(data[at]) : 0;
  };
  // The segments before the pixels, each with a marker and a big-endian length.
  for (size_t at = 2; byte(at) == 0xFF && byte(at + 1) != 0xDA;
       at += 2 + (byte(at + 2) << 8 | byte(at + 3))) {
    constexpr std::array<uint8_t, 6> kExif{'E', 'x', 'i', 'f', 0, 0};
    if (byte(at + 1) != 0xE1 || at + 10 > data.size() || !StartsWith(data.subspan(at + 4), kExif)) {
      continue;
    }
    const size_t tiff = at + 10;
    const bool little = byte(tiff) == 'I';
    const auto u16 = [&](size_t offset) {
      return little ? byte(offset) | byte(offset + 1) << 8 : byte(offset) << 8 | byte(offset + 1);
    };
    const auto u32 = [&](size_t offset) {
      return little ? u16(offset) | u16(offset + 2) << 16 : u16(offset) << 16 | u16(offset + 2);
    };
    const size_t directory = tiff + u32(tiff + 4);
    for (size_t i = 0; i < u16(directory); ++i) {
      const size_t entry = directory + 2 + (12 * i);
      if (u16(entry) == 0x0112) {
        const uint32_t value = u16(entry + 8);
        return value >= 1 && value <= 8 ? static_cast<int>(value) : 1;
      }
    }
    break;
  }
  return 1;
}

// Mirrors and turns as the EXIF orientation says.
Raster Orient(Raster from, int orientation, size_t channels) {
  if (orientation == 1) {
    return from;
  }
  // 5 to 8 swap the axes; then these mirror the source.
  const bool transpose = orientation >= 5;
  const bool mirror_x =
    orientation == 2 || orientation == 3 || orientation == 7 || orientation == 8;
  const bool mirror_y =
    orientation == 3 || orientation == 4 || orientation == 6 || orientation == 7;
  const size_t width = from.size.width;
  const size_t height = from.size.height;
  Raster to{.pixels = std::vector<uint8_t>(from.pixels.size()), .size = from.size};
  if (transpose) {
    std::swap(to.size.width, to.size.height);
  }
  size_t out = 0;
  for (size_t y = 0; y < to.size.height; ++y) {
    for (size_t x = 0; x < to.size.width; ++x) {
      size_t source_x = transpose ? y : x;
      size_t source_y = transpose ? x : y;
      source_x = mirror_x ? width - 1 - source_x : source_x;
      source_y = mirror_y ? height - 1 - source_y : source_y;
      std::memcpy(&to.pixels[out], &from.pixels[(source_y * width + source_x) * channels],
                  channels);
      out += channels;
    }
  }
  return to;
}

std::expected<DecodedImage, Error> DecodeJpeg(std::span<const std::byte> data,
                                              const DecodeRequest& request) {
  const std::unique_ptr<void, decltype(&tj3Destroy)> handle(tj3Init(TJINIT_DECOMPRESS),
                                                            &tj3Destroy);
  if (!handle) {
    return Fail("JPEG: cannot start the decoder");
  }
  const auto fail = [&handle] {
    return Fail(std::format("JPEG: {}", tj3GetErrorStr(handle.get())));
  };
  const auto* bytes = reinterpret_cast<const unsigned char*>(data.data());
  // A truncated file is only a warning to libjpeg, which fills the rest with gray. The limit on
  // scans keeps a crafted progressive file from taking forever.
  if (tj3Set(handle.get(), TJPARAM_STOPONWARNING, 1) != 0 ||
      tj3Set(handle.get(), TJPARAM_SCANLIMIT, 100) != 0 ||
      tj3DecompressHeader(handle.get(), bytes, data.size()) != 0) {
    return fail();
  }
  const int width = tj3Get(handle.get(), TJPARAM_JPEGWIDTH);
  const int height = tj3Get(handle.get(), TJPARAM_JPEGHEIGHT);
  // Also refuses the -1 of a file without an image.
  if (const auto checked = CheckSize(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
      !checked) {
    return std::unexpected(checked.error());
  }

  // The stored image is reduced first, then turned.
  const int orientation = ExifOrientation(data);
  DecodeRequest turned = request;
  if (turned.size && orientation >= 5) {
    std::swap(turned.size->width, turned.size->height);
  }
  const PixelSize stored{.width = static_cast<uint32_t>(width),
                         .height = static_cast<uint32_t>(height)};
  PixelSize natural = stored;
  if (orientation >= 5) {
    std::swap(natural.width, natural.height);
  }
  if (request.measure) {
    return DecodedImage{.natural_size = natural};
  }
  const PixelSize target = DecodedSize(stored, turned, false);

  // The decoder can halve up to three times itself, except for lossless JPEG.
  tjscalingfactor scale{.num = 1, .denom = 1};
  while (scale.denom < 8 && tj3Get(handle.get(), TJPARAM_LOSSLESS) != 1 &&
         TJSCALED(width, scale) > static_cast<int>(target.width) &&
         TJSCALED(height, scale) > static_cast<int>(target.height)) {
    scale.denom *= 2;
  }
  Raster raster{.size = {.width = static_cast<uint32_t>(TJSCALED(width, scale)),
                         .height = static_cast<uint32_t>(TJSCALED(height, scale))}};
  raster.pixels.resize(size_t{raster.size.width} * raster.size.height * 4);
  if (tj3SetScalingFactor(handle.get(), scale) != 0 ||
      tj3Decompress8(handle.get(), bytes, data.size(), raster.pixels.data(), 0, TJPF_RGBA) != 0) {
    return fail();
  }
  Finish(raster.pixels, request.mask);
  raster =
    Orient(Reduce(std::move(raster), target, request.mask), orientation, request.mask ? 1 : 4);
  return DecodedImage{.bitmap = ToBitmap(std::move(raster), request.mask), .natural_size = natural};
}

// Whether the text may be an SVG: markup with an <svg element.
bool LooksLikeSvg(std::string_view text) {
  if (text.starts_with("\xEF\xBB\xBF")) {
    text.remove_prefix(3);
  }
  const size_t start = text.find_first_not_of(" \t\r\n");
  return start != std::string_view::npos && text[start] == '<' &&
         text.find("<svg") != std::string_view::npos;
}

}  // namespace

PixelSize ReducedSize(PixelSize natural, std::optional<PixelSize> wanted) {
  if (!wanted) {
    return natural;
  }
  PixelSize size = natural;
  while (size.width > 1 || size.height > 1) {
    const PixelSize half{.width = (size.width + 1) / 2, .height = (size.height + 1) / 2};
    if (half.width < wanted->width || half.height < wanted->height) {
      break;
    }
    size = half;
  }
  return size;
}

PixelSize FittedSize(PixelSize natural, std::optional<PixelSize> wanted, bool cover) {
  const PixelSize box = wanted.value_or(natural);
  double width = std::min(box.width, kMaxImageSide);
  double height = std::min(box.height, kMaxImageSide);
  const double across = width / natural.width;
  const double down = height / natural.height;
  // Covering must not make the longer side too long.
  const double longest = double{kMaxImageSide} / std::max(natural.width, natural.height);
  const double scale = cover ? std::min(std::max(across, down), longest) : std::min(across, down);
  width = natural.width * scale;
  height = natural.height * scale;
  const double excess = std::sqrt(width * height / static_cast<double>(kMaxImagePixels));
  if (excess > 1) {
    width = std::floor(width / excess);
    height = std::floor(height / excess);
  }
  const auto side = [](double length) {
    return static_cast<uint32_t>(std::clamp(std::round(length), 1.0, double{kMaxImageSide}));
  };
  return {.width = side(width), .height = side(height)};
}

PixelSize DecodedSize(PixelSize natural, const DecodeRequest& request, bool scalable) {
  const PixelSize shown = FittedSize(natural, request.size, request.cover);
  if (scalable) {
    return shown;
  }
  return ReducedSize(natural, request.size ? std::optional(shown) : std::nullopt);
}

std::expected<DecodedImage, Error> DecodeImage(std::span<const std::byte> data,
                                               const DecodeRequest& request) {
  if (data.size() > kMaxImageBytes) {
    return Fail("image data is too long");
  }
  constexpr std::array<uint8_t, 8> kPng{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  constexpr std::array<uint8_t, 3> kJpeg{0xFF, 0xD8, 0xFF};
  if (StartsWith(data, kPng)) {
    return DecodePng(data, request);
  }
  if (StartsWith(data, kJpeg)) {
    return DecodeJpeg(data, request);
  }
  const std::string_view text(reinterpret_cast<const char*>(data.data()), data.size());
  if (LooksLikeSvg(text)) {
    return DecodeSvg(text, request);
  }
  return Fail("unknown image format");
}

std::expected<std::vector<std::byte>, Error> ReadImageFile(const std::string& path) {
  // Checked before opening, which would wait for the writer of a pipe.
  std::error_code error;
  if (!std::filesystem::is_regular_file(path, error)) {
    return Fail(std::format("{}: {}", path, error ? error.message() : "not a regular file"));
  }
  std::ifstream file(path, std::ios::binary);
  std::vector<std::byte> data;
  std::array<char, 65536> chunk{};
  // Read until the end, as some files, such as those in /proc, do not know their size.
  while (file && data.size() <= kMaxImageBytes) {
    file.read(chunk.data(), chunk.size());
    const auto bytes = std::as_bytes(std::span(chunk).first(static_cast<size_t>(file.gcount())));
    data.insert(data.end(), bytes.begin(), bytes.end());
  }
  if (!file.eof() || data.size() > kMaxImageBytes) {
    return Fail(std::format("{}: cannot be read or is too long", path));
  }
  return data;
}

}  // namespace mimikit
