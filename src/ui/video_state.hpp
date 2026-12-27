#ifndef MIMIKIT_UI_VIDEO_STATE_HPP_
#define MIMIKIT_UI_VIDEO_STATE_HPP_

#include <cstddef>
#include <expected>
#include <memory>
#include <mutex>
#include <span>
#include <utility>

#include "mimikit/error.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/video.hpp"
#include "scene/bitmap.hpp"

namespace mimikit {

class App;

namespace detail {

// Converts one pushed frame to a premultiplied-RGBA Bitmap, the form the renderers draw. Validates
// the size and the buffer as PushFrame describes. Reads nothing but `pixels`, so it runs on any
// thread. `stride` is the bytes between rows, from the top.
std::expected<std::shared_ptr<const Bitmap>, Error> MakeVideoBitmap(
  std::span<const std::byte> pixels, int width, int height, int stride, VideoFormat format);

// What the copies of a VideoStream and the widgets that show it share.
//
// A pushed frame waits in one place until the UI thread takes it, and a newer one replaces it
// there. So however far the UI thread is behind, no more than one frame waits.
class VideoState {
 public:
  // `app` is null only in tests, where PushFrame shows the frame at once.
  explicit VideoState(App* app) : app_(app) {}
  VideoState(const VideoState&) = delete;
  VideoState& operator=(const VideoState&) = delete;

  App* app() const { return app_; }

  // Has `bitmap` wait for ShowWaiting. Returns whether that must be called on the UI thread for it;
  // not if a call for an older frame is still due. Any thread.
  bool Offer(std::shared_ptr<const Bitmap> bitmap) {
    // The frame that is replaced goes with `bitmap`, after the lock.
    const std::scoped_lock lock(mutex_);
    std::swap(waiting_, bitmap);
    return !std::exchange(due_, true);
  }

  // Shows the frame that waits. UI thread only.
  void ShowWaiting() {
    std::shared_ptr<const Bitmap> bitmap;
    {
      const std::scoped_lock lock(mutex_);
      bitmap = std::move(waiting_);
      due_ = false;
    }
    frame_.set(std::move(bitmap));
  }

  // The frame that is shown; null before the first one. UI thread only.
  const Signal<std::shared_ptr<const Bitmap>>& frame() const { return frame_; }

  static VideoStream Wrap(std::shared_ptr<VideoState> state) {
    return VideoStream(std::move(state));
  }

 private:
  App* const app_;
  Signal<std::shared_ptr<const Bitmap>> frame_{nullptr};
  std::mutex mutex_;  // Guards what follows.
  std::shared_ptr<const Bitmap> waiting_;
  bool due_ = false;  // ShowWaiting will be called.
};

}  // namespace detail
}  // namespace mimikit

#endif  // MIMIKIT_UI_VIDEO_STATE_HPP_
