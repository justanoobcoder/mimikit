#ifndef MIMIKIT_IMAGE_DECODER_HPP_
#define MIMIKIT_IMAGE_DECODER_HPP_

// Turns the bytes of an image file into a Bitmap. Free functions without global state, callable
// from any thread. The input is untrusted.

#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "core/pixel_size.hpp"
#include "mimikit/error.hpp"
#include "scene/bitmap.hpp"

namespace mimikit {

// An image may be at most this wide or high, and have at most this many pixels, which is 256 MiB
// decoded. A file, or the bytes given, may be at most kMaxImageBytes long.
inline constexpr uint32_t kMaxImageSide = 16384;
inline constexpr uint64_t kMaxImagePixels = uint64_t{8192} * 8192;
inline constexpr size_t kMaxImageBytes = size_t{64} << 20;
// A GIF or WebP with a larger canvas is not animated, only its first frame is shown.
inline constexpr uint64_t kMaxAnimationPixels = uint64_t{4096} * 4096;

struct DecodeRequest {
  // The size wanted, in physical pixels; without one, the natural size.
  std::optional<PixelSize> size{};
  // Keeps only the alpha channel, as for an icon.
  bool mask = false;
  // The image is to cover `size`, not to fit into it.
  bool cover = false;
  // Only the natural size is wanted, which takes no time and memory for the pixels. The result has
  // no bitmap, and errors in the pixels are not noticed.
  bool measure = false;
};

struct DecodedImage {
  std::shared_ptr<const Bitmap> bitmap{};  // Null if only the size was wanted.
  PixelSize natural_size{};
  // An SVG, which is drawn at any size, see DecodedSize.
  bool scalable = false;
  // A GIF or WebP with more than one frame and a canvas of at most kMaxAnimationPixels, for
  // CreateAnimation. Also known when only the size was wanted.
  bool animated = false;
};

// The size that an image of `natural` size that is not an SVG is reduced to for `wanted`: halved,
// rounding up, for as long as both sides stay at least as long as wanted. Never larger than
// `natural`.
PixelSize ReducedSize(PixelSize natural, std::optional<PixelSize> wanted);

// The largest size of the shape of `natural` that fits into `wanted`, or into the natural size,
// within kMaxImageSide and kMaxImagePixels. With `cover`, the smallest that covers `wanted`.
PixelSize FittedSize(PixelSize natural, std::optional<PixelSize> wanted, bool cover = false);

// The size of the bitmap that `request` gets for an image of `natural` size. A `scalable` one, an
// SVG, is drawn at its FittedSize, and any other image reduced to no less than that.
PixelSize DecodedSize(PixelSize natural, const DecodeRequest& request, bool scalable);

// Decodes a PNG, a JPEG, a GIF, a WebP or an SVG, told apart by their content. A JPEG is turned as
// its EXIF orientation says. Of an animated GIF or WebP, only the first frame is decoded.
std::expected<DecodedImage, Error> DecodeImage(std::span<const std::byte> data,
                                               const DecodeRequest& request);

// Reads the regular file at `path`, of at most kMaxImageBytes. Never waits for a pipe or a device.
std::expected<std::vector<std::byte>, Error> ReadImageFile(const std::string& path);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_DECODER_HPP_
