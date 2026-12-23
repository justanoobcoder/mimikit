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

// Whether there is more than one frame, which takes no decoding.
bool HasSeveralFrames(std::span<const std::byte> data) {
  const WebPData bytes = ToWebpData(data);
  const std::unique_ptr<WebPDemuxer, decltype(&WebPDemuxDelete)> demuxer(WebPDemux(&bytes),
                                                                         &WebPDemuxDelete);
  return demuxer && WebPDemuxGetI(demuxer.get(), WEBP_FF_FRAME_COUNT) > 1;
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
  const bool animated = features.has_animation != 0 &&
                        uint64_t{natural.width} * natural.height <= kMaxAnimationPixels &&
                        HasSeveralFrames(data);
  if (request.measure) {
    return DecodedImage{.natural_size = natural, .animated = animated};
  }
  Raster raster{.size = natural};
  if (features.has_animation != 0) {
    auto frames = OpenWebp(data);
    if (!frames) {
      return std::unexpected(frames.error());
    }
    // The canvas has the size in the header, or the demuxer has refused the file.
    if (const auto first = (*frames)->Next(); !first || !*first) {
      return Fail(kBroken);
    }
    const std::span<const uint8_t> canvas = (*frames)->canvas();
    raster.pixels.assign(canvas.begin(), canvas.end());
  } else {
    raster.pixels.resize(size_t{natural.width} * natural.height * 4);
    if (WebPDecodeRGBAInto(bytes, data.size(), raster.pixels.data(), raster.pixels.size(),
                           static_cast<int>(natural.width * 4)) == nullptr) {
      return Fail(kBroken);
    }
  }
  return DecodedImage{.bitmap = ToReducedBitmap(std::move(raster), request),
                      .natural_size = natural,
                      .animated = animated};
}

}  // namespace mimikit
