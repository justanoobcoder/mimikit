#include "image/svg_decoder.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <lunasvg.h>

#include "image/fail.hpp"
#include "image/svg_guard.hpp"

namespace mimikit {
namespace {

// A side of the document in its own units, as whole pixels; 0 if it has none.
uint32_t Side(float length) {
  // Also false for NaN.
  return length > 0 ? static_cast<uint32_t>(std::ceil(std::fmin(length, 1e6F))) : 0;
}

}  // namespace

std::expected<DecodedImage, Error> DecodeSvg(std::string_view svg, const DecodeRequest& request) {
  const auto safe = GuardSvg(svg);
  if (!safe) {
    return std::unexpected(safe.error());
  }
  const std::unique_ptr<lunasvg::Document> document =
    lunasvg::Document::loadFromData(safe->data(), safe->size());
  if (!document) {
    return Fail("SVG cannot be read");
  }
  const PixelSize natural{.width = Side(document->width()), .height = Side(document->height())};
  if (natural.width == 0 || natural.height == 0) {
    return Fail("SVG has no size");
  }
  if (request.measure) {
    return DecodedImage{.natural_size = natural, .scalable = true};
  }
  const PixelSize size = DecodedSize(natural, request, true);
  const lunasvg::Bitmap drawn =
    document->renderToBitmap(static_cast<int>(size.width), static_cast<int>(size.height));
  if (drawn.isNull()) {
    return Fail("SVG cannot be drawn");
  }

  const size_t channels = request.mask ? 1 : 4;
  std::vector<uint8_t> pixels(size_t{size.width} * size.height * channels);
  uint8_t* out = pixels.data();
  for (size_t y = 0; y < size.height; ++y) {
    const uint8_t* row = drawn.data() + (y * static_cast<size_t>(drawn.stride()));
    for (size_t x = 0; x < size.width; ++x) {
      // Premultiplied ARGB in a word of the machine's byte order.
      uint32_t argb = 0;
      std::memcpy(&argb, row + (x * 4), sizeof(argb));
      if (request.mask) {
        *out++ = static_cast<uint8_t>(argb >> 24);
        continue;
      }
      for (const int shift : {16, 8, 0, 24}) {
        *out++ = static_cast<uint8_t>(argb >> shift);
      }
    }
  }
  return DecodedImage{
    .bitmap = std::make_shared<const Bitmap>(
      size, request.mask ? BitmapFormat::kMask : BitmapFormat::kRgba, std::move(pixels)),
    .natural_size = natural,
    .scalable = true};
}

}  // namespace mimikit
