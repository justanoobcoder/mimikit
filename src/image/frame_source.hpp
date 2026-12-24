#ifndef MIMIKIT_IMAGE_FRAME_SOURCE_HPP_
#define MIMIKIT_IMAGE_FRAME_SOURCE_HPP_

#include <chrono>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>

#include "core/pixel_size.hpp"
#include "mimikit/error.hpp"

namespace mimikit {

// The frames of one image format, composed one after another on a canvas: what DecodeImage takes
// the first frame from, and what an AnimationDecoder plays. Not thread-safe, but bound to no
// thread.
class FrameSource {
 public:
  FrameSource() = default;
  FrameSource(const FrameSource&) = delete;
  FrameSource& operator=(const FrameSource&) = delete;
  virtual ~FrameSource() = default;

  virtual PixelSize size() const = 0;
  // RGBA of size(), as the last call of Next left it, and valid until the next call of Next or
  // Rewind. Whether its colors are straight, premultiplied() says.
  virtual std::span<const uint8_t> canvas() const = 0;
  // Whether the canvas has its colors premultiplied by alpha, else they are straight.
  virtual bool premultiplied() const = 0;
  // How often all frames are played; 0 for ever. Only certain once Next has returned no frame.
  virtual int plays() const = 0;
  // Composes the next frame, and returns for how long the file says that it is shown, or nullopt
  // after the last one. A source without any frame is an error. After an error the source must not
  // be used again.
  virtual std::expected<std::optional<std::chrono::milliseconds>, Error> Next() = 0;
  // Goes back to the first frame and a clear canvas.
  virtual void Rewind() = 0;

 protected:
  FrameSource(FrameSource&&) = default;
  FrameSource& operator=(FrameSource&&) = default;
};

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_FRAME_SOURCE_HPP_
