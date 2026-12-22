#ifndef MIMIKIT_IMAGE_SVG_DECODER_HPP_
#define MIMIKIT_IMAGE_SVG_DECODER_HPP_

#include <expected>
#include <string_view>

#include "image/decoder.hpp"
#include "mimikit/error.hpp"

namespace mimikit {

// Draws an SVG for DecodeImage, without text, raster images and patterns. It loads no file and no
// font. The natural size is that of the document in its own units, rounded up.
std::expected<DecodedImage, Error> DecodeSvg(std::string_view svg, const DecodeRequest& request);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_DECODER_HPP_
