#ifndef MIMIKIT_VIDEO_HPP_
#define MIMIKIT_VIDEO_HPP_

// A stream of decoded frames that an app pushes in near real time, such as from a camera.

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>

#include "mimikit/error.hpp"

namespace mimikit {

class App;

namespace detail {
class VideoState;
}  // namespace detail

// How the bytes of a pushed frame are laid out: eight bits a channel, packed, one frame a call.
// More layouts, such as planar NV12 or a zero-copy handle, can be added without changing the ones
// here or the way PushFrame is called.
enum class VideoFormat : uint8_t {
  kRgba8,  // Red, green, blue, alpha, in that order in memory.
  kBgra8,  // Blue, green, red, alpha; swizzled to RGBA when the frame is taken.
};

// A live source of frames for one or more Video widgets. A cheap shared handle like Signal: copies
// share one stream, so the widget and the code that pushes frames each keep their own.
//
// The frames need not be pushed on the UI thread: PushFrame copies and converts the pixels on the
// thread that calls it, then hands the ready frame to the UI thread through App::Post. So it never
// blocks the UI thread, never lays the window out again, and only repaints the widgets that show
// the stream. Several streams can run at once, each shown by one or more Video widgets.
//
// Thread-safety: PushFrame is callable from any thread. The App given to Create must outlive the
// stream, and the app must stop pushing before it destroys the App (as for App::Post). Keep at
// least one copy of the stream on the UI thread, which a Video widget that shows it does, for as
// long as frames are pushed.
class VideoStream {
 public:
  // An empty stream, which shows nothing and whose PushFrame fails.
  VideoStream() = default;

  // Creates a stream whose frames reach the UI thread through `app`. `app` is kept by reference, so
  // it must outlive the stream and must not be moved meanwhile (as for App::Post).
  static VideoStream Create(App& app);

  // Takes one decoded frame and shows it on the next frame of every Video widget that has this
  // stream. `pixels` holds `height` rows of `format`, each `stride` bytes wide, from the top; a row
  // is `width` pixels, so `stride` is at least `width * 4`. The alpha is kept as given, which an
  // opaque frame leaves at 255. The pixels are copied, so the caller may reuse the buffer at once.
  //
  // Callable from any thread. Returns an error, and shows nothing, for an empty stream, a width or
  // height that is not positive or larger than 16384, a `stride` below one row, or `pixels` shorter
  // than the rows need. A frame pushed while no widget shows the stream is kept as the latest one.
  std::expected<void, Error> PushFrame(std::span<const std::byte> pixels, int width, int height,
                                       int stride, VideoFormat format) const;

  // Compares which stream it is, not what it holds, like ImageSource: two calls of Create give
  // different streams.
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
