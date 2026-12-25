#ifndef MIMIKIT_UI_TRANSITION_HPP_
#define MIMIKIT_UI_TRANSITION_HPP_

#include <algorithm>
#include <chrono>

namespace mimikit {

// A value that moves from where it is to a target in a fixed time, slowing down. It only computes:
// a widget asks for frames while IsMoving. Times come from Widget::Now and Painter::now; one before
// the last MoveTo counts as its start.
class Transition {
 public:
  using TimePoint = std::chrono::steady_clock::time_point;

  explicit Transition(std::chrono::milliseconds duration) : duration_(duration) {}

  // Is at `target` at once.
  void Jump(float target) { from_ = target_ = target; }

  // Heads for `target`, from where it is at `now`. Does nothing if it already does. With an
  // `overshoot` it goes past the target and comes back: by 2% of the way at 0.8, by 10% at 1.7.
  // That takes a quarter longer, so that the way back is seen.
  void MoveTo(float target, TimePoint now, float overshoot = 0) {
    if (target != target_) {
      from_ = At(now);
      target_ = target;
      start_ = now;
      overshoot_ = overshoot;
    }
  }

  float At(TimePoint now) const {
    const float left = 1 - std::clamp(Seconds(now - start_) / Seconds(Duration()), 0.0F, 1.0F);
    // A cubic ease-out, exact at both ends.
    return target_ - ((target_ - from_) * left * left * (left - (overshoot_ * (1 - left))));
  }

  bool IsMoving(TimePoint now) const { return from_ != target_ && now - start_ < Duration(); }

 private:
  std::chrono::milliseconds Duration() const {
    return overshoot_ > 0 ? duration_ * 5 / 4 : duration_;
  }
  static float Seconds(std::chrono::steady_clock::duration time) {
    return std::chrono::duration<float>(time).count();
  }

  std::chrono::milliseconds duration_;
  TimePoint start_{};
  float from_ = 0;
  float target_ = 0;
  float overshoot_ = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_TRANSITION_HPP_
