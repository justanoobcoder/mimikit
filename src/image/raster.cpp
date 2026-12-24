#include "image/raster.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <utility>

#include "image/fail.hpp"

namespace mimikit {
namespace {

// Averages squares of four pixels. An odd last column or row is averaged with itself.
Raster Halve(std::span<const uint8_t> from, PixelSize size, size_t channels) {
  const size_t width = size.width;
  const size_t height = size.height;
  Raster to{.size = {.width = (size.width + 1) / 2, .height = (size.height + 1) / 2}};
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
          return from[(pixel * channels) + channel];
        };
        to.pixels[out++] = static_cast<uint8_t>(
          (at(top + left) + at(top + right) + at(bottom + left) + at(bottom + right) + 2) / 4);
      }
    }
  }
  return to;
}

}  // namespace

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

void Finish(std::vector<uint8_t>& pixels, bool mask) {
  for (size_t at = 0; at < pixels.size(); at += 4) {
    const uint32_t alpha = pixels[at + 3];
    if (mask) {
      pixels[at / 4] = static_cast<uint8_t>(alpha);
      continue;
    }
    if (alpha == 255) {
      continue;  // Most pixels, which are premultiplied already.
    }
    for (size_t channel = 0; channel < 3; ++channel) {
      pixels[at + channel] = static_cast<uint8_t>(((pixels[at + channel] * alpha) + 127) / 255);
    }
  }
  if (mask) {
    pixels.resize(pixels.size() / 4);
    pixels.shrink_to_fit();
  }
}

Raster Reduce(Raster raster, PixelSize target, bool mask) {
  while (raster.size != target) {
    raster = Halve(raster.pixels, raster.size, mask ? 1 : 4);
  }
  return raster;
}

std::shared_ptr<const Bitmap> ToBitmap(Raster raster, bool mask) {
  return std::make_shared<const Bitmap>(
    raster.size, mask ? BitmapFormat::kMask : BitmapFormat::kRgba, std::move(raster.pixels));
}

std::shared_ptr<const Bitmap> ToReducedBitmap(Raster straight, const DecodeRequest& request) {
  Finish(straight.pixels, request.mask);
  const PixelSize target = DecodedSize(straight.size, request, false);
  return ToBitmap(Reduce(std::move(straight), target, request.mask), request.mask);
}

std::shared_ptr<const Bitmap> ToReducedBitmap(std::span<const uint8_t> canvas, PixelSize size,
                                              bool premultiplied, const DecodeRequest& request) {
  const PixelSize target = DecodedSize(size, request, false);
  if (premultiplied && !request.mask) {
    // The first halving can read the canvas itself, which saves a copy of all of it.
    Raster raster = target != size ? Halve(canvas, size, 4)
                                   : Raster{.pixels = {canvas.begin(), canvas.end()}, .size = size};
    return ToBitmap(Reduce(std::move(raster), target, false), false);
  }
  return ToReducedBitmap({.pixels = {canvas.begin(), canvas.end()}, .size = size}, request);
}

}  // namespace mimikit
