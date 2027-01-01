#ifndef MIMIKIT_IMAGE_RASTER_HPP_
#define MIMIKIT_IMAGE_RASTER_HPP_

// What the decoders share: pixels on their way to a Bitmap. Free functions without global state.

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <span>
#include <vector>

#include "core/pixel_size.hpp"
#include "image/decoder.hpp"
#include "mimikit/error.hpp"
#include "scene/bitmap.hpp"

namespace mimikit {

// Rows from the top, without padding.
struct Raster {
  std::vector<uint8_t> pixels{};
  PixelSize size{};
};

bool StartsWith(std::span<const std::byte> data, std::span<const uint8_t> prefix);

// Refuses a size beyond the limits of decoder.hpp, before anything is allocated for it.
std::expected<void, Error> CheckSize(uint32_t width, uint32_t height);

// Turns straight RGBA into premultiplied RGBA, in place.
void Premultiply(std::span<uint8_t> pixels);

// Does that, or keeps only the alpha.
void Finish(std::vector<uint8_t>& pixels, bool mask);

// Halves an image of `size` once, without a copy of all of it: `read` gives each row, from the top,
// as premultiplied RGBA.
Raster HalveRows(PixelSize size, const std::function<void(size_t y, std::span<uint8_t> row)>& read);

// Halves premultiplied (or mask) pixels until they have the `target` size.
Raster Reduce(Raster raster, PixelSize target, bool mask);

// Takes over the finished pixels.
std::shared_ptr<const Bitmap> ToBitmap(Raster raster, bool mask);

// Finishes straight RGBA of the natural size and reduces it as `request` says.
std::shared_ptr<const Bitmap> ToReducedBitmap(Raster straight, const DecodeRequest& request);

// The same for a canvas that stays as it is, of RGBA that may be `premultiplied` already.
std::shared_ptr<const Bitmap> ToReducedBitmap(std::span<const uint8_t> canvas, PixelSize size,
                                              bool premultiplied, const DecodeRequest& request);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_RASTER_HPP_
