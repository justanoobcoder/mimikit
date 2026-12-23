#include "image/webp_decoder.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>

#include <webp/decode.h>
#include <webp/demux.h>

#include "image/fail.hpp"
#include "image/raster.hpp"

namespace mimikit {
namespace {

constexpr const char* kBroken = "WebP: the file is broken";

using Decoder = std::unique_ptr<WebPAnimDecoder, decltype(&WebPAnimDecoderDelete)>;

WebPData ToWebpData(std::span<const std::byte> data) {
  return {.bytes = reinterpret_cast<const uint8_t*>(data.data()), .size = data.size()};
}

// libwebpdemux composes the frames, as their blending and disposal say.
class WebpFrames final : public FrameSource {
 public:
  WebpFrames(Decoder decoder, const WebPAnimInfo& info)
      : decoder_(std::move(decoder)), info_(info) {}

  PixelSize size() const override {
    return {.width = info_.canvas_width, .height = info_.canvas_height};
  }
  std::span<const uint8_t> canvas() const override { return canvas_; }
  // Straight, so that Finish premultiplies it, and rounds as for a still image.
  bool premultiplied() const override { return false; }
  int plays() const override { return static_cast<int>(info_.loop_count); }

  std::expected<std::optional<std::chrono::milliseconds>, Error> Next() override {
    if (WebPAnimDecoderHasMoreFrames(decoder_.get()) == 0) {
      return std::nullopt;
    }
    uint8_t* pixels = nullptr;
    int timestamp = 0;  // Of the end of the frame.
    if (WebPAnimDecoderGetNext(decoder_.get(), &pixels, &timestamp) == 0) {
      return Fail(kBroken);
    }
    canvas_ = {pixels, size_t{info_.canvas_width} * info_.canvas_height * 4};
    const std::chrono::milliseconds duration(int64_t{timestamp} - int64_t{shown_until_});
    shown_until_ = timestamp;
    return duration;
  }

  void Rewind() override {
    WebPAnimDecoderReset(decoder_.get());
    canvas_ = {};
    shown_until_ = 0;
  }

 private:
  Decoder decoder_;
  WebPAnimInfo info_;
  std::span<const uint8_t> canvas_;  // Owned by decoder_.
  int shown_until_ = 0;
};

using Demuxer = std::unique_ptr<WebPDemuxer, decltype(&WebPDemuxDelete)>;

// Draws the first frame of an animation into its canvas, which is zeroed, as the canvas of
// libwebpdemux is before that frame. WebPAnimDecoder would keep two canvases beside `into`.
bool DecodeFirstFrame(const WebPDemuxer& demuxer, Raster& into) {
  WebPIterator frame;
  if (WebPDemuxGetFrame(&demuxer, 1, &frame) == 0) {
    return false;
  }
  const uint8_t* const bytes = frame.fragment.bytes;
  const size_t size = frame.fragment.size;
  WebPBitstreamFeatures features;
  bool drawn = WebPGetFeatures(bytes, size, &features) == VP8_STATUS_OK && frame.x_offset >= 0 &&
               frame.y_offset >= 0 &&
               int64_t{frame.x_offset} + features.width <= int64_t{into.size.width} &&
               int64_t{frame.y_offset} + features.height <= int64_t{into.size.height};
  if (drawn) {
    const size_t at = ((static_cast<size_t>(frame.y_offset) * into.size.width) +
                       static_cast<size_t>(frame.x_offset)) *
                      4;
    drawn = WebPDecodeRGBAInto(bytes, size, &into.pixels[at], into.pixels.size() - at,
                               static_cast<int>(into.size.width * 4)) != nullptr;
  }
  WebPDemuxReleaseIterator(&frame);
  return drawn;
}

}  // namespace

bool IsWebp(std::span<const std::byte> data) {
  constexpr std::array<uint8_t, 4> kRiff{'R', 'I', 'F', 'F'};
  constexpr std::array<uint8_t, 4> kWebp{'W', 'E', 'B', 'P'};
  return data.size() >= 12 && StartsWith(data, kRiff) && StartsWith(data.subspan(8), kWebp);
}

std::expected<std::unique_ptr<FrameSource>, Error> OpenWebp(std::span<const std::byte> data) {
  WebPAnimDecoderOptions options;
  if (WebPAnimDecoderOptionsInit(&options) == 0) {
    return Fail("WebP: cannot start the decoder");
  }
  options.color_mode = MODE_RGBA;
  const WebPData bytes = ToWebpData(data);
  Decoder decoder(WebPAnimDecoderNew(&bytes, &options), &WebPAnimDecoderDelete);
  WebPAnimInfo info;
  if (!decoder || WebPAnimDecoderGetInfo(decoder.get(), &info) == 0) {
    return Fail(kBroken);
  }
  return std::make_unique<WebpFrames>(std::move(decoder), info);
}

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
  // Only an animation needs the demuxer, which is null for one that is broken or cut off.
  const WebPData whole = ToWebpData(data);
  const Demuxer demuxer(features.has_animation != 0 ? WebPDemux(&whole) : nullptr,
                        &WebPDemuxDelete);
  const bool animated = demuxer &&
                        uint64_t{natural.width} * natural.height <= kMaxAnimationPixels &&
                        WebPDemuxGetI(demuxer.get(), WEBP_FF_FRAME_COUNT) > 1;
  if (request.measure) {
    return DecodedImage{.natural_size = natural, .animated = animated};
  }
  Raster raster{.pixels = std::vector<uint8_t>(size_t{natural.width} * natural.height * 4),
                .size = natural};
  const bool decoded =
    features.has_animation != 0
      ? demuxer && DecodeFirstFrame(*demuxer, raster)
      : WebPDecodeRGBAInto(bytes, data.size(), raster.pixels.data(), raster.pixels.size(),
                           static_cast<int>(natural.width * 4)) != nullptr;
  if (!decoded) {
    return Fail(kBroken);
  }
  return DecodedImage{.bitmap = ToReducedBitmap(std::move(raster), request),
                      .natural_size = natural,
                      .animated = animated};
}

}  // namespace mimikit
