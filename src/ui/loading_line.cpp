// LoadingLine: a Separator that shows when something is going on.

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <utility>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/accessible_name.hpp"
#include "ui/follow.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// The streak is this part of the line long, and passes over it in this time: from when its head
// comes in at the left until its tail is gone at the right.
constexpr float kStreakLength = 0.4F;
constexpr std::chrono::milliseconds kPassTime{1200};

class LoadingLineWidget final : public Widget {
 public:
  explicit LoadingLineWidget(LoadingLineOptions options)
      : Widget(Role::kProgressBar),
        thickness_(std::max(options.thickness, style::kSeparatorWidth)),
        side_(options.side) {
    name_.Start(*this, std::move(options.accessible_name));
    Follow(color_effect_, std::move(options.color), [this](const ThemedColor& color) {
      if (color != color_) {
        color_ = color;
        RequestPaint();
      }
    });
    Follow(active_effect_, std::move(options.active), [this](bool active) {
      if (active == active_) {
        return;
      }
      active_ = active;
      // Now rather than in Paint, so that it is seen even if it is over before the next frame. A
      // pass that was not painted to its end, as the line was out of view, does not count.
      if (active && FindRoot() != nullptr && (!start_ || Now() - *start_ >= kPassTime)) {
        start_ = Now();
      }
      RequestPaint();
    });
  }

  void Paint(Painter& painter) override {
    painter.DrawSeparator({.x = bounds().x, .y = LineTop()}, bounds().width,
                          painter.theme().border);
    if (!start_ && active_) {
      start_ = painter.now();
    }
    if (!start_) {
      return;
    }
    auto passed = painter.now() - *start_;
    if (passed >= kPassTime) {
      if (!active_) {
        start_.reset();
        return;
      }
      passed %= kPassTime;
      start_ = painter.now() - passed;
    }
    // Only while painted, so a line out of view asks for nothing.
    RequestPaint();
    using Seconds = std::chrono::duration<float>;
    PaintStreak(painter, Seconds(passed) / Seconds(kPassTime));
  }

  void Describe(AccessibleNode& node) const override {
    node.name = name_.text();
    if (!active_) {
      node.bounds = {};  // Not visible, as there is no progress to tell.
    }
  }

 protected:
  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& /*context*/) override {
    return {.height = thickness_};
  }

 private:
  float LineTop() const {
    return side_ == StreakSide::kAbove ? bounds().y + thickness_ - style::kSeparatorWidth
                                       : bounds().y;
  }

  // Draws what is within the line of the streak, `way` from 0 to 1 through its pass.
  void PaintStreak(Painter& painter, float way) const {
    const float length = bounds().width * kStreakLength;
    const float tail = (way * (bounds().width + length)) - length;
    const float left = std::max(tail, 0.0F);
    const float right = std::min(tail + length, bounds().width);
    if (right <= left) {
      return;
    }
    // In whole pixels from the edge that it shares with the line, so that they meet at any scale.
    // At a fractional one, the other edge can be a pixel outside bounds(), as the thickness is the
    // same at any place.
    const float height = painter.Thickness(thickness_);
    float top = painter.Snapped({.y = LineTop()}).y;
    if (side_ == StreakSide::kAbove) {
      top += painter.Thickness(style::kSeparatorWidth) - height;
    }
    const Color color = ResolveMark(painter.theme(), color_);
    painter.DrawRect(
      {.rect = {.x = bounds().x + left, .y = top, .width = right - left, .height = height},
       .fill = Faded(color, (left - tail) / length),
       .fill_end = Faded(color, (right - tail) / length),
       .fill_across = true});
  }

  const float thickness_;
  const StreakSide side_;
  ThemedColor color_;
  bool active_ = false;
  // Of the pass that goes on; none at rest.
  std::optional<std::chrono::steady_clock::time_point> start_;
  AccessibleName name_;
  // Last, so that they stop before what they write to is destroyed.
  std::optional<Effect> color_effect_;
  std::optional<Effect> active_effect_;
};

}  // namespace

Element LoadingLine(LoadingLineOptions options) {
  return Element(std::make_unique<LoadingLineWidget>(std::move(options)));
}

}  // namespace mimikit
