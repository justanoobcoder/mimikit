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

}  // namespace mimikit
