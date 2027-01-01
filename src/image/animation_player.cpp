#include "image/animation_player.hpp"

#include <chrono>
#include <ctime>
#include <utility>

namespace mimikit::detail {
namespace {

// Returns the CPU time that this thread has used, 0 if it cannot be told. Unlike a clock on the
// wall, it does not count against a frame that the machine is busy with something else.
std::chrono::nanoseconds ThreadTime() {
  timespec time{};
  if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) != 0) {
    return {};
  }
  return std::chrono::seconds(time.tv_sec) + std::chrono::nanoseconds(time.tv_nsec);
}

}  // namespace

class AnimationPlayer::FrameJob final : public Job {
 public:
  FrameJob(std::weak_ptr<AnimationPlayer> player, ImageState::Input input,
           std::unique_ptr<AnimationDecoder> decoder, DecodeRequest request)
      : player_(std::move(player)),
        input_(std::move(input)),
        decoder_(std::move(decoder)),
        request_(request) {}

  void Run() override {
    // All that a worker may do with the player, which belongs to the UI thread.
    if (player_.expired()) {
      return;
    }
    if (!decoder_) {
      auto data = ReadInput(input_);
      if (!data) {
        frame_ = std::unexpected(data.error());
        return;
      }
      auto decoder = CreateAnimation(*std::move(data));
      if (!decoder) {
        frame_ = std::unexpected(decoder.error());
        return;
      }
      decoder_ = *std::move(decoder);
    }
    const std::chrono::nanoseconds start = ThreadTime();
    frame_ = decoder_->Next(request_);
    cost_ = ThreadTime() - start;
  }

  void Finish() override {
    const std::shared_ptr<AnimationPlayer> player = player_.lock();
    if (player && frame_) {
      player->Complete(std::move(decoder_), *std::move(frame_), cost_);
    }
  }

 private:
  std::weak_ptr<AnimationPlayer> player_;
  ImageState::Input input_;
  std::unique_ptr<AnimationDecoder> decoder_;
  DecodeRequest request_;
  // None if nobody wanted it.
  std::optional<std::expected<std::optional<AnimationFrame>, Error>> frame_;
  std::chrono::nanoseconds cost_{0};  // Of decoding it.
};

AnimationPlayer::Step AnimationPlayer::Turn(TimePoint now) {
  if (next_ && (!current_ || now >= Due())) {
    // The frame follows the one before without a gap, unless this comes so late that it would
    // already be over.
    since_ = current_ && now - Due() <= next_->duration ? Due() : now;
    current_ = std::exchange(next_, std::nullopt);
  }
  waiting_ = false;
  Step step{.bitmap = current_ ? current_->bitmap : nullptr};
  if (current_ && now < Due()) {
    if ((next_ || !over_) && now >= wake_) {
      wake_ = Due();
      step.wake = wake_;
    }
  } else {
    waiting_ = !over_;
  }
  return step;
}

std::unique_ptr<Job> AnimationPlayer::Start(const DecodeRequest& request) {
  if (next_ || running_ || over_) {
    return nullptr;
  }
  running_ = true;
  return std::make_unique<FrameJob>(weak_from_this(), input_, std::move(decoder_), request);
}

void AnimationPlayer::Complete(std::unique_ptr<AnimationDecoder> decoder,
                               std::expected<std::optional<AnimationFrame>, Error> frame,
                               std::chrono::nanoseconds cost) {
  running_ = false;
  const bool arrived = frame && *frame;
  if (arrived && debt_.Add(cost, (*frame)->duration)) {
    decoder_ = std::move(decoder);
  } else {
    over_ = true;  // The decoder goes with its canvas and the bytes.
  }
  if (arrived) {
    next_ = *std::move(frame);  // Also the last one: it is paid for.
  } else if (current_) {
    return;  // The last frame stays, so there is nothing new to paint.
  }
  // Last, as the widget may be painted at once.
  if (std::exchange(waiting_, false)) {
    paint_();
  }
}

}  // namespace mimikit::detail
