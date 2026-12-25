#include "image/svg_decoder.hpp"

#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

#include "image/fail.hpp"
#include "image/raster.hpp"
#include "image/svg_document.hpp"
#include "image/svg_renderer.hpp"

namespace mimikit {
namespace {

// A side of the document, which is positive, as whole pixels.
uint32_t Side(double length) { return static_cast<uint32_t>(std::ceil(std::fmin(length, 1e6))); }

}  // namespace

std::expected<DecodedImage, Error> DecodeSvg(std::string_view svg, const DecodeRequest& request) {
  const std::expected<SvgDocument, Error> document = SvgDocument::Parse(svg);
  if (!document) {
    return std::unexpected(document.error());
  }
  const std::expected<SvgSize, Error> measured = MeasureSvg(*document);
  if (!measured) {
    return std::unexpected(measured.error());
  }
  const PixelSize natural{.width = Side(measured->width), .height = Side(measured->height)};
  if (request.measure) {
    return DecodedImage{.natural_size = natural, .scalable = true};
  }
  const PixelSize size = DecodedSize(natural, request, true);
  std::expected<std::vector<uint8_t>, Error> pixels = DrawSvg(*document, size);
  if (!pixels) {
    return std::unexpected(pixels.error());
  }
  if (request.mask) {
    std::vector<uint8_t>& values = *pixels;
    const size_t count = values.size() / 4;
    for (size_t i = 0; i < count; ++i) {
      values[i] = values[(i * 4) + 3];
    }
    values.resize(count);
    values.shrink_to_fit();
  }
  return DecodedImage{
    .bitmap = ToBitmap({.pixels = *std::move(pixels), .size = size}, request.mask),
    .natural_size = natural,
    .scalable = true};
}

}  // namespace mimikit
