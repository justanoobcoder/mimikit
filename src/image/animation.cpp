#include "image/animation.hpp"

#include <cstdint>
#include <span>
#include <utility>

#include "image/fail.hpp"
#include "image/frame_source.hpp"
#include "image/gif_decoder.hpp"
#include "image/raster.hpp"
#include "image/webp_decoder.hpp"

namespace mimikit {
namespace {

using std::chrono::milliseconds;

class SourceAnimation final : public AnimationDecoder {
 public:
  SourceAnimation(std::shared_ptr<const std::vector<std::byte>> data,
                  std::unique_ptr<FrameSource> source)
      : data_(std::move(data)), source_(std::move(source)) {}

  std::expected<std::optional<AnimationFrame>, Error> Next(const DecodeRequest& request) override {
    if (!source_) {
      return std::nullopt;
    }
    auto shown = source_->Next();
    if (shown && !*shown) {
      // The end of a pass. Only one more is tried, so that a source without frames ends.
      ++played_;
      if (const int plays = source_->plays(); plays == 0 || played_ < plays) {
        source_->Rewind();
        shown = source_->Next();
      }
    }
    if (!shown) {
      source_.reset();
      return std::unexpected(shown.error());
    }
    if (!*shown) {
      source_.reset();  // Frees the canvas.
      return std::nullopt;
    }
    const std::span<const uint8_t> canvas = source_->canvas();
    milliseconds duration = **shown;
    if (duration <= milliseconds(10)) {
      duration = milliseconds(100);
    }
    return AnimationFrame{
      .bitmap = ToReducedBitmap({.pixels = {canvas.begin(), canvas.end()}, .size = source_->size()},
                                request),
      .duration = duration};
  }

 private:
  std::shared_ptr<const std::vector<std::byte>> data_;  // What source_ reads.
  std::unique_ptr<FrameSource> source_;                 // Null once the animation is over.
  int played_ = 0;                                      // Whole passes.
};

std::expected<std::unique_ptr<FrameSource>, Error> OpenSource(std::span<const std::byte> data) {
  if (IsWebp(data)) {
    return OpenWebp(data);
  }
  auto reader = GifReader::Open(data);
  if (!reader) {
    return std::unexpected(reader.error());
  }
  return std::make_unique<GifReader>(*std::move(reader));
}

}  // namespace

std::expected<std::unique_ptr<AnimationDecoder>, Error> CreateAnimation(
  std::shared_ptr<const std::vector<std::byte>> data) {
  if (!IsGif(*data) && !IsWebp(*data)) {
    return Fail("only a GIF or a WebP can be animated");
  }
  // Before anything is allocated for the canvas.
  const auto measured = DecodeImage(*data, {.measure = true});
  if (!measured) {
    return std::unexpected(measured.error());
  }
  const PixelSize size = measured->natural_size;
  if (uint64_t{size.width} * size.height > kMaxAnimationPixels) {
    return Fail("the image is too large to be animated");
  }
  auto source = OpenSource(*data);
  if (!source) {
    return std::unexpected(source.error());
  }
  return std::make_unique<SourceAnimation>(std::move(data), *std::move(source));
}

}  // namespace mimikit
