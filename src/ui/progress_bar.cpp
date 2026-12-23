// ProgressBar: how far something has come.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/accessible_name.hpp"
#include "ui/follow.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// Without a value, a part this long goes to one end and back in this time.
constexpr float kPartLength = 0.3F;
constexpr std::chrono::milliseconds kRoundTrip{2000};

// Returns where along its way, from 0 to 1, that part is at `now`.
float PartPlace(std::chrono::steady_clock::time_point now) {
  using Seconds = std::chrono::duration<float>;
  const float turns = Seconds(now.time_since_epoch() % kRoundTrip) / Seconds(kRoundTrip);
  return 1 - std::abs(1 - (2 * turns));
}

class ProgressBarWidget final : public Widget {
 public:
  explicit ProgressBarWidget(ProgressBarOptions options) : Widget(Role::kProgressBar) {
    name_.Start(*this, std::move(options.accessible_name));
    Follow(value_effect_, std::move(options.value), [this](std::optional<double> value) {
      if (value) {
        value = std::isnan(*value) ? 0 : std::clamp(*value, 0.0, 1.0);
      }
      if (value != value_) {
        value_ = value;
        RequestPaint();
      }
    });
  }

  void Paint(Painter& painter) override {
    const Theme& theme = painter.theme();
    Rect track{.x = bounds().x,
               .y = bounds().y + std::max((bounds().height - style::kTrackHeight) / 2, 0.0F),
               .width = bounds().width,
               .height = style::kTrackHeight};
    const float radius = style::kTrackHeight / 2;
    painter.DrawRect({.rect = track, .radius = radius, .fill = theme.field_border});
    if (value_) {
      track.width *= static_cast<float>(*value_);
    } else {
      // Only while painted, so a bar out of view asks for nothing.
      RequestPaint();
      track.x += PartPlace(painter.now()) * track.width * (1 - kPartLength);
      track.width *= kPartLength;
    }
    painter.DrawRect({.rect = track, .radius = radius, .fill = theme.accent});
  }

  void Describe(AccessibleNode& node) const override {
    node.name = name_.text();
    if (value_) {
      node.value = {.now = *value_, .max = 1};
    }
  }

 protected:
  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& /*context*/) override {
    return {.width = style::kProgressBarWidth, .height = style::kTrackHeight};
  }
  float OnMinWidth(LayoutContext& /*context*/) override { return style::kFieldMinWidth; }

 private:
  std::optional<double> value_;
  AccessibleName name_;
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> value_effect_;
};

}  // namespace

Element ProgressBar(ProgressBarOptions options) {
  return Element(std::make_unique<ProgressBarWidget>(std::move(options)));
}

}  // namespace mimikit
