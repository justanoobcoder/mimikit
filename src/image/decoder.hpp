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

struct DecodeRequest {
  // The size wanted, in physical pixels; without one, the natural size.
  std::optional<PixelSize> size{};
  // Keeps only the alpha channel, as for an icon.
  bool mask = false;
};

struct DecodedImage {
  std::shared_ptr<const Bitmap> bitmap{};
  PixelSize natural_size{};
};

// The size that a PNG or JPEG of `natural` size is reduced to for `wanted`: halved, rounding up,
// for as long as both sides stay at least as long as wanted. Never larger than `natural`.
PixelSize ReducedSize(PixelSize natural, std::optional<PixelSize> wanted);

// Decodes a PNG or a JPEG, told apart by their first bytes. A JPEG is turned as its EXIF
// orientation says.
std::expected<DecodedImage, Error> DecodeImage(std::span<const std::byte> data,
                                               const DecodeRequest& request);

// Reads the regular file at `path`, of at most kMaxImageBytes. Never waits for a pipe or a device.
std::expected<std::vector<std::byte>, Error> ReadImageFile(const std::string& path);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_DECODER_HPP_
