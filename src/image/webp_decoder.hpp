#ifndef MIMIKIT_IMAGE_WEBP_DECODER_HPP_
#define MIMIKIT_IMAGE_WEBP_DECODER_HPP_

#include <cstddef>
#include <expected>
#include <span>

#include "image/decoder.hpp"
#include "mimikit/error.hpp"

namespace mimikit {

// Decodes a WebP, as DecodeImage says. Of an animated one, the first frame on its canvas.
std::expected<DecodedImage, Error> DecodeWebp(std::span<const std::byte> data,
                                              const DecodeRequest& request);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_WEBP_DECODER_HPP_
