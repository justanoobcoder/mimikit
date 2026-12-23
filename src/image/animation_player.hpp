#ifndef MIMIKIT_IMAGE_ANIMATION_PLAYER_HPP_
#define MIMIKIT_IMAGE_ANIMATION_PLAYER_HPP_

#include <chrono>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

#include "image/animation.hpp"
#include "image/decoder.hpp"
#include "image/image_state.hpp"
#include "mimikit/app.hpp"
#include "mimikit/error.hpp"
#include "scene/bitmap.hpp"

namespace mimikit::detail {

// Plays one animated image for one widget: says which frame is shown when, and has the next one
// decoded on a worker meanwhile. Holds those two frames and no more. UI thread only.
//
// The decoder travels with the job that uses it, so there is at most one job, and no lock. A player
// that is not asked does nothing: it starts no job, asks for no frame and no time.
class AnimationPlayer : public std::enable_shared_from_this<AnimationPlayer> {
 public:
  using TimePoint = std::chrono::steady_clock::time_point;

  struct Step {
    // The frame to show; null until the first one is there.
    std::shared_ptr<const Bitmap> bitmap{};
    // When to ask again, if a time has to be set: the caller has a frame painted then.
    std::optional<TimePoint> wake{};
  };

  // Call it through std::make_shared, as the jobs refer to the player weakly. `paint` is called
  // once a frame has arrived that the last Advance was waiting for, or the first one never will,
  // and must lead to another Advance if the image is still seen. It is destroyed with the player.
  AnimationPlayer(ImageState::Input input, std::function<void()> paint)
      : input_(std::move(input)), paint_(std::move(paint)) {}
  AnimationPlayer(const AnimationPlayer&) = delete;
  AnimationPlayer& operator=(const AnimationPlayer&) = delete;

  // Whether no frame has come and none will, so that the still image is all there is to show.
  bool gave_up() const { return over_ && !current_ && !next_; }

  // Returns the frame for `now`, for a widget that is being painted. Once the current frame has
  // been shown for its duration, the next one takes its place, one at a time: after a pause the
  // animation goes on from where it was, without catching up. If a frame is missing, hands `run` a
  // job that decodes it as `request` says, such as for WorkerPool::Queue, unless one is on its way.
  //
  // Once the animation is over, or a frame cannot be decoded, the last frame stays.
  template <typename Run>
  Step Advance(TimePoint now, const DecodeRequest& request, Run&& run) {
    Step step = Turn(now);
    if (std::unique_ptr<Job> job = Start(request)) {
      std::forward<Run>(run)(std::move(job));
    }
    return step;
  }

 private:
  class FrameJob;

  // Takes the next frame if it is time.
  Step Turn(TimePoint now);
  // Returns the job for the frame that is missing, or null if none is to be started.
  std::unique_ptr<Job> Start(const DecodeRequest& request);
  // Takes what a job brought back. `decoder` is null if it could not be made.
  void Complete(std::unique_ptr<AnimationDecoder> decoder,
                std::expected<std::optional<AnimationFrame>, Error> frame);
  // When the current frame, which there must be, has been shown for long enough.
  TimePoint Due() const { return since_ + current_->duration; }

  ImageState::Input input_;
  std::function<void()> paint_;
  std::unique_ptr<AnimationDecoder> decoder_;  // Null before the first job, and while one runs.
  std::optional<AnimationFrame> current_;
  std::optional<AnimationFrame> next_;
  TimePoint since_;       // Since when current_ counts as shown.
  TimePoint wake_{};      // The latest of Step::wake; a timer cannot be taken back.
  bool running_ = false;  // A job is on its way.
  bool over_ = false;     // No frame is to come any more.
  bool waiting_ = false;  // The last Advance wanted a frame that was not there.
};

}  // namespace mimikit::detail

#endif  // MIMIKIT_IMAGE_ANIMATION_PLAYER_HPP_
