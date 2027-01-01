#ifndef MIMIKIT_UI_VIDEO_STATE_HPP_
#define MIMIKIT_UI_VIDEO_STATE_HPP_

#include <cstddef>
#include <expected>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "core/pixel_size.hpp"
#include "mimikit/error.hpp"
#include "mimikit/video.hpp"
#include "scene/bitmap.hpp"

namespace mimikit {

class App;

namespace detail {

struct VideoFrame {
  std::shared_ptr<const Bitmap> bitmap{};  // Null for no frame.
  PixelSize natural{};                     // As it was pushed; the bitmap may be smaller.
};

// Makes a frame of what was given to VideoStream::PushFrame, reduced for a place of `wanted`
// physical pixels as an image is, see ReducedSize. Any thread.
std::expected<VideoFrame, Error> MakeVideoFrame(std::span<const std::byte> pixels, int width,
                                                int height, int stride, VideoFormat format,
                                                std::optional<PixelSize> wanted);

// A widget that shows a stream. UI thread only.
class VideoViewer {
 public:
  VideoViewer() = default;
  VideoViewer(const VideoViewer&) = delete;
  VideoViewer& operator=(const VideoViewer&) = delete;

  // VideoState::shown has changed. Must not add or remove viewers.
  virtual void OnFrame() = 0;

 protected:
  ~VideoViewer() = default;
};

// What the copies of a VideoStream and the widgets that show it share. It holds no signal, so any
// thread may drop the last copy.
//
// A pushed frame waits in one place until the UI thread takes it, and a newer one replaces it
// there. So however far the UI thread is behind, no more than one frame waits. Without a viewer it
// waits for the next one, and the UI thread is not woken.
class VideoState {
 public:
  // `app` is null only in tests, where PushFrame shows the frame at once.
  explicit VideoState(App* app) : app_(app) {}
  VideoState(const VideoState&) = delete;
  VideoState& operator=(const VideoState&) = delete;

  App* app() const { return app_; }

  // Has `frame` wait for ShowWaiting. Returns whether that must be called on the UI thread for it;
  // not if a call for an older frame is still due, or nobody would see it. Any thread.
  bool Offer(VideoFrame frame);
  // The size that the largest viewer shows a frame at; nothing before one was painted. Any thread.
  std::optional<PixelSize> wanted() const;

  // The rest is for the UI thread only.

  // Shows the frame that waits.
  void ShowWaiting();
  const VideoFrame& shown() const { return shown_; }

  // `viewer` must be removed before it is destroyed. The first one finds the latest frame.
  void Add(VideoViewer& viewer);
  void Remove(const VideoViewer& viewer);
  // `viewer` shows a whole frame in `size` physical pixels, for the frames from now on.
  void SetWanted(const VideoViewer& viewer, PixelSize size);

  static VideoStream Wrap(std::shared_ptr<VideoState> state) {
    return VideoStream(std::move(state));
  }

 private:
  struct Viewer {
    VideoViewer* widget = nullptr;
    std::optional<PixelSize> wanted{};  // Once it was painted.
  };

  App* const app_;
  VideoFrame shown_;
  mutable std::mutex mutex_;  // Guards what follows.
  VideoFrame waiting_;
  bool due_ = false;             // ShowWaiting will be called.
  std::vector<Viewer> viewers_;  // Only the UI thread writes it, so it reads it without the lock.
};

}  // namespace detail
}  // namespace mimikit

#endif  // MIMIKIT_UI_VIDEO_STATE_HPP_
