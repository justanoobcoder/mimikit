#ifndef MIMIKIT_IMAGE_WEBP_DECODER_HPP_
#define MIMIKIT_IMAGE_WEBP_DECODER_HPP_

#include <cstddef>
#include <expected>
#include <memory>
#include <span>

#include "image/decoder.hpp"
#include "image/frame_source.hpp"
#include "mimikit/error.hpp"

namespace mimikit {

// Whether the data starts as a WebP does.
bool IsWebp(std::span<const std::byte> data);

// The frames of a WebP, also of one that is not animated. Its count of loops is the number of
// plays, as the format says and as Chromium reads it. Allocates two canvases at once, for any size
// that the format allows, so the caller refuses a canvas over kMaxAnimationPixels first. `data`
// must outlive the source.
std::expected<std::unique_ptr<FrameSource>, Error> OpenWebp(std::span<const std::byte> data);

// Decodes a WebP, as DecodeImage says. Of an animated one, the first frame on its canvas.
std::expected<DecodedImage, Error> DecodeWebp(std::span<const std::byte> data,
                                              const DecodeRequest& request);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_WEBP_DECODER_HPP_
