#include "webp_builder.hpp"

#include <memory>
#include <span>

#include <doctest/doctest.h>
#include <webp/encode.h>
#include <webp/mux.h>

namespace mimikit {

std::vector<std::byte> MakeAnimatedWebp(int width, int height, const std::vector<WebpFrame>& frames,
                                        int loops) {
  WebPAnimEncoderOptions options;
  WebPConfig config;
  REQUIRE(WebPAnimEncoderOptionsInit(&options) != 0);
  REQUIRE(WebPConfigInit(&config) != 0);
  options.anim_params.loop_count = loops;
  config.lossless = 1;
  config.exact = 1;
  const std::unique_ptr<WebPAnimEncoder, decltype(&WebPAnimEncoderDelete)> encoder(
    WebPAnimEncoderNew(width, height, &options), &WebPAnimEncoderDelete);
  int time = 0;
  for (const WebpFrame& frame : frames) {
    WebPPicture picture;
    REQUIRE(WebPPictureInit(&picture) != 0);
    picture.use_argb = 1;
    picture.width = width;
    picture.height = height;
    REQUIRE(WebPPictureImportRGBA(&picture, frame.pixels.data(), width * 4) != 0);
    REQUIRE(WebPAnimEncoderAdd(encoder.get(), &picture, time, &config) != 0);
    WebPPictureFree(&picture);
    time += frame.duration;
  }
  REQUIRE(WebPAnimEncoderAdd(encoder.get(), nullptr, time, nullptr) != 0);
  WebPData data;
  WebPDataInit(&data);
  REQUIRE(WebPAnimEncoderAssemble(encoder.get(), &data) != 0);
  const auto bytes = std::as_bytes(std::span(data.bytes, data.size));
  std::vector<std::byte> webp(bytes.begin(), bytes.end());
  WebPDataClear(&data);
  return webp;
}

std::vector<std::byte> MakeWebpOfParts(int width, int height, const std::vector<WebpPart>& parts) {
  const std::unique_ptr<WebPMux, decltype(&WebPMuxDelete)> mux(WebPMuxNew(), &WebPMuxDelete);
  for (const WebpPart& part : parts) {
    uint8_t* encoded = nullptr;
    const size_t size =
      WebPEncodeLosslessRGBA(part.pixels.data(), part.width, part.height, part.width * 4, &encoded);
    REQUIRE(size > 0);
    WebPMuxFrameInfo frame{};
    frame.bitstream = {.bytes = encoded, .size = size};
    frame.x_offset = part.x;
    frame.y_offset = part.y;
    frame.duration = 100;
    frame.id = WEBP_CHUNK_ANMF;
    frame.dispose_method = WEBP_MUX_DISPOSE_NONE;
    frame.blend_method = WEBP_MUX_NO_BLEND;
    REQUIRE(WebPMuxPushFrame(mux.get(), &frame, 1) == WEBP_MUX_OK);
    WebPFree(encoded);
  }
  const WebPMuxAnimParams params{.bgcolor = 0, .loop_count = 0};
  REQUIRE(WebPMuxSetAnimationParams(mux.get(), &params) == WEBP_MUX_OK);
  REQUIRE(WebPMuxSetCanvasSize(mux.get(), width, height) == WEBP_MUX_OK);
  WebPData data;
  WebPDataInit(&data);
  REQUIRE(WebPMuxAssemble(mux.get(), &data) == WEBP_MUX_OK);
  const auto bytes = std::as_bytes(std::span(data.bytes, data.size));
  std::vector<std::byte> webp(bytes.begin(), bytes.end());
  WebPDataClear(&data);
  return webp;
}

}  // namespace mimikit
