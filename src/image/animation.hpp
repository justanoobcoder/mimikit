#ifndef MIMIKIT_IMAGE_ANIMATION_HPP_
#define MIMIKIT_IMAGE_ANIMATION_HPP_

// Decodes an animated GIF or WebP frame by frame. The input is untrusted.

#include <chrono>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <vector>

#include "image/decoder.hpp"
#include "mimikit/error.hpp"
#include "scene/bitmap.hpp"

namespace mimikit {

struct AnimationFrame {
  std::shared_ptr<const Bitmap> bitmap{};
  // For how long it is shown: what the file says, but 100 ms where that is 10 ms or less, as in
  // browsers.
  std::chrono::milliseconds duration{};
};

// The frames of an animation in the order in which they are shown, one pass after another, as often
// as the file says. Holds the compressed bytes and what the format needs to compose the next frame,
// such as a canvas or two, never all frames. Not thread-safe:
// used by one thread at a time, which need not be the same one for every call.
class AnimationDecoder {
 public:
  AnimationDecoder() = default;
  AnimationDecoder(const AnimationDecoder&) = delete;
  AnimationDecoder& operator=(const AnimationDecoder&) = delete;
  virtual ~AnimationDecoder() = default;

  // Decodes the next frame, in the size and format that `request` asks for, as DecodeImage does;
  // `measure` is ignored. Returns nullopt once all passes have been played. An error in a frame is
  // returned once, and nullopt after it.
  virtual std::expected<std::optional<AnimationFrame>, Error> Next(
    const DecodeRequest& request) = 0;
};

// Makes the decoder of a GIF or a WebP, also of one with a single frame. Refuses a canvas of more
// than kMaxAnimationPixels. Errors in the frames are only noticed by Next. `data` must not be null.
std::expected<std::unique_ptr<AnimationDecoder>, Error> CreateAnimation(
  std::shared_ptr<const std::vector<std::byte>> data);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_ANIMATION_HPP_
