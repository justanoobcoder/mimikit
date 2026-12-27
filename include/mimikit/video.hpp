#ifndef MIMIKIT_VIDEO_HPP_
#define MIMIKIT_VIDEO_HPP_

// A stream of decoded frames that an app pushes in near real time, such as from a camera.

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <utility>

#include "mimikit/error.hpp"

namespace mimikit {

class App;

namespace detail {
class VideoState;
}  // namespace detail

// How the bytes of a pushed frame are laid out. Both have four bytes a pixel, with straight alpha.
enum class VideoFormat : uint8_t {
  kRgba8,  // Red, green, blue, alpha, in that order in memory.
  kBgra8,  // Blue, green, red, alpha; swizzled to RGBA when the frame is taken.
};

// Takes the frames that a Video shows. A cheap handle: copies are the same stream, any thread may
// have and drop them, and several widgets may show one stream.
//
//   const ui::VideoStream camera = ui::VideoStream::Create(app);
//   std::jthread decoder([camera](std::stop_token stop) { ... camera.PushFrame(...); });
class VideoStream {
 public:
  // An empty stream, which shows nothing and whose PushFrame fails.
  VideoStream() = default;

  // `app` must be there and stay where it is whenever PushFrame is called, as for App::Post. So end
  // the threads that push before the App is destroyed.
  static VideoStream Create(App& app);

  // Shows a frame of `width` by `height` pixels from the next repaint on, unless a newer one is
  // there by then. `pixels` has the rows from the top, each `stride` bytes after the one before,
  // and is not used after the call. Callable from any thread, for as long as the App is there.
  //
  // The work is done on the calling thread: the pixels are copied, and halved while they stay at
  // least as large as the largest Video shows them. So call it on the thread that decodes. The UI
  // thread only repaints, and lays out nothing.
  //
  // Fails for an empty stream, a frame without pixels, of more than 16384 pixels a side or 8192 x
  // 8192 in all, a `stride` shorter than a row, or too few `pixels`.
  std::expected<void, Error> PushFrame(std::span<const std::byte> pixels, int width, int height,
                                       int stride, VideoFormat format) const;

  // Whether both are the same stream.
  bool operator==(const VideoStream&) const = default;

  // For the widgets of the library; null for an empty stream.
  detail::VideoState* state() const { return state_.get(); }

 private:
  friend class detail::VideoState;

  explicit VideoStream(std::shared_ptr<detail::VideoState> state) : state_(std::move(state)) {}

  std::shared_ptr<detail::VideoState> state_;
};

}  // namespace mimikit

#endif  // MIMIKIT_VIDEO_HPP_
