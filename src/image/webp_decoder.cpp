#include "image/webp_decoder.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <utility>

#include <webp/decode.h>
#include <webp/demux.h>

#include "image/fail.hpp"
#include "image/raster.hpp"

namespace mimikit {
namespace {

constexpr const char* kBroken = "WebP: the file is broken";

// Draws the first frame of an animation onto its canvas, `into`.
std::expected<void, Error> DecodeFirstFrame(std::span<const std::byte> data, Raster& into) {
  const WebPData bytes{.bytes = reinterpret_cast<const uint8_t*>(data.data()), .size = data.size()};
  WebPAnimDecoderOptions options;
  if (WebPAnimDecoderOptionsInit(&options) == 0) {
    return Fail("WebP: cannot start the decoder");
  }
  options.color_mode = MODE_RGBA;
  const std::unique_ptr<WebPAnimDecoder, decltype(&WebPAnimDecoderDelete)> decoder(
    WebPAnimDecoderNew(&bytes, &options), &WebPAnimDecoderDelete);
  uint8_t* canvas = nullptr;
  int timestamp = 0;
  // The canvas has the size in the header, or the demuxer has refused the file.
  if (!decoder || WebPAnimDecoderGetNext(decoder.get(), &canvas, &timestamp) == 0) {
    return Fail(kBroken);
  }
  std::copy_n(canvas, into.pixels.size(), into.pixels.data());
  return {};
}

}  // namespace

std::expected<DecodedImage, Error> DecodeWebp(std::span<const std::byte> data,
                                              const DecodeRequest& request) {
  const auto* bytes = reinterpret_cast<const uint8_t*>(data.data());
  WebPBitstreamFeatures features;
  if (WebPGetFeatures(bytes, data.size(), &features) != VP8_STATUS_OK) {
    return Fail(kBroken);
  }
  const PixelSize natural{.width = static_cast<uint32_t>(features.width),
                          .height = static_cast<uint32_t>(features.height)};
  if (const auto checked = CheckSize(natural.width, natural.height); !checked) {
    return std::unexpected(checked.error());
  }
  if (request.measure) {
    return DecodedImage{.natural_size = natural};
  }
  Raster raster{.pixels = std::vector<uint8_t>(size_t{natural.width} * natural.height * 4),
                .size = natural};
  if (features.has_animation != 0) {
    if (const auto decoded = DecodeFirstFrame(data, raster); !decoded) {
      return std::unexpected(decoded.error());
    }
  } else if (WebPDecodeRGBAInto(bytes, data.size(), raster.pixels.data(), raster.pixels.size(),
                                static_cast<int>(natural.width * 4)) == nullptr) {
    return Fail(kBroken);
  }
  return DecodedImage{.bitmap = ToReducedBitmap(std::move(raster), request),
                      .natural_size = natural};
}

}  // namespace mimikit
