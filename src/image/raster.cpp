#include "image/raster.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <functional>
#include <utility>

#include "image/fail.hpp"

namespace mimikit {
namespace {

PixelSize Half(PixelSize size) {
  return {.width = (size.width + 1) / 2, .height = (size.height + 1) / 2};
}

// Averages squares of four pixels of two rows of `width` pixels. An odd last column is averaged
// with itself. Plain pointers and a constant number of channels, for the compiler to vectorize it.
template <size_t Channels>
void HalveRow(const uint8_t* top, const uint8_t* bottom, size_t width, uint8_t* to) {
  const size_t whole = width / 2 * Channels;
  for (size_t out = 0; out < whole; out += Channels) {
    for (size_t channel = 0; channel < Channels; ++channel) {
      const size_t left = (2 * out) + channel;
      const size_t right = left + Channels;
      to[out + channel] =
        static_cast<uint8_t>((top[left] + top[right] + bottom[left] + bottom[right] + 2) / 4);
    }
  }
  if (width % 2 != 0) {
    for (size_t channel = 0; channel < Channels; ++channel) {
      const size_t last = (2 * whole) + channel;
      to[whole + channel] = static_cast<uint8_t>((top[last] + bottom[last] + 1) / 2);
    }
  }
}

// Halves both sides. An odd last row is averaged with itself.
template <size_t Channels>
Raster Halve(std::span<const uint8_t> from, PixelSize size) {
  Raster to{.size = Half(size)};
  const size_t row = size.width * Channels;
  const size_t to_row = to.size.width * Channels;
  to.pixels.resize(to_row * to.size.height);
  for (size_t y = 0; y < to.size.height; ++y) {
    const size_t bottom = std::min<size_t>((2 * y) + 1, size.height - 1);
    HalveRow<Channels>(&from[2 * y * row], &from[bottom * row], size.width, &to.pixels[y * to_row]);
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

void Premultiply(std::span<uint8_t> pixels) {
  uint8_t all = 255;
  for (size_t at = 3; at < pixels.size(); at += 4) {
    all &= pixels[at];
  }
  if (all == 255) {
    return;  // Opaque, as most are.
  }
  for (size_t at = 0; at < pixels.size(); at += 4) {
    const uint32_t alpha = pixels[at + 3];
    if (alpha == 255) {
      continue;
    }
    for (size_t channel = 0; channel < 3; ++channel) {
      pixels[at + channel] = static_cast<uint8_t>(((pixels[at + channel] * alpha) + 127) / 255);
    }
  }
}

void Finish(std::vector<uint8_t>& pixels, bool mask) {
  if (!mask) {
    Premultiply(pixels);
    return;
  }
  for (size_t at = 0; at < pixels.size(); at += 4) {
    pixels[at / 4] = pixels[at + 3];
  }
  pixels.resize(pixels.size() / 4);
  pixels.shrink_to_fit();
}

Raster HalveRows(PixelSize size,
                 const std::function<void(size_t y, std::span<uint8_t> row)>& read) {
  Raster to{.size = Half(size)};
  const size_t row = size_t{size.width} * 4;
  const size_t to_row = size_t{to.size.width} * 4;
  to.pixels.resize(to_row * to.size.height);
  std::vector<uint8_t> top(row);
  std::vector<uint8_t> bottom(row);
  for (size_t y = 0; y < to.size.height; ++y) {
    read(2 * y, top);
    read(std::min<size_t>((2 * y) + 1, size.height - 1), bottom);
    HalveRow<4>(top.data(), bottom.data(), size.width, &to.pixels[y * to_row]);
  }
  return to;
}

Raster Reduce(Raster raster, PixelSize target, bool mask) {
  while (raster.size != target) {
    raster = mask ? Halve<1>(raster.pixels, raster.size) : Halve<4>(raster.pixels, raster.size);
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
    Raster raster = target != size ? Halve<4>(canvas, size)
                                   : Raster{.pixels = {canvas.begin(), canvas.end()}, .size = size};
    return ToBitmap(Reduce(std::move(raster), target, false), false);
  }
  return ToReducedBitmap({.pixels = {canvas.begin(), canvas.end()}, .size = size}, request);
}

}  // namespace mimikit
