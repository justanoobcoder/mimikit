// Slider: a knob on a track that chooses a number of a range.

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/follow.hpp"
#include "ui/pressable.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// The knob with that room.
constexpr float kSlot = style::kSliderKnobSize + (2 * style::kToggleRingSpace);
// Of a step: less than this is rounding.
constexpr double kStepSlack = 1e-9;
// Without a step, the keys move by this part of the range.
constexpr double kKeyParts = 100;

class SliderWidget final : public Pressable {
 public:
  explicit SliderWidget(SliderOptions options)
      : Pressable(Role::kSlider, std::move(options.disabled)),
        value_(options.value),
        min_(options.min),
        max_(options.max),
        step_(std::isfinite(options.step) && options.step > 0 ? options.step : 0),
        marks_(options.marks) {
    FollowName(std::move(options.accessible_name));
    Follow(value_effect_, Prop<double>(value_), [this](double value) {
      // Not by the place of the knob, which may be the same for two values.
      if (const double shown = usable() ? Clamped(value) : 0; shown != shown_) {
        shown_ = shown;
        RequestPaint();
      }
    });
  }

  bool drags() const override { return true; }

  void OnPointer(const PointerEvent& event) override {
    Pressable::OnPointer(event);
    const bool primary = event.button == PointerButton::kPrimary;
    const bool dragged = dragging_;
    if (event.action == PointerAction::kPress && primary) {
      dragging_ = look().state != State::kDisabled;
    }
    if (!dragging_) {
      return;
    }
    if (event.action != PointerAction::kLeave) {
      DragTo(event.position.x);
    }
    if (event.action == PointerAction::kLeave ||
        (event.action == PointerAction::kRelease && primary)) {
      dragging_ = false;
    }
    // A moved knob asks for itself.
    if (dragging_ != dragged) {
      RequestPaint();
    }
  }

  bool OnKey(const KeyEvent& event) override {
    if (!event.pressed || HasCommandModifier(event.modifiers) || look().state == State::kDisabled) {
      return false;
    }
    int steps = 0;
    switch (event.key) {
      case Key::kLeft:
      case Key::kDown:
        steps = -1;
        break;
      case Key::kRight:
      case Key::kUp:
        steps = 1;
        break;
      case Key::kPageDown:
        steps = -10;
        break;
      case Key::kPageUp:
        steps = 10;
        break;
      case Key::kHome:
      case Key::kEnd:
        break;
      default:
        return false;
    }
    // Also at an end, so that a Scroll around the slider does not move instead.
    if (usable()) {
      if (event.key == Key::kHome || event.key == Key::kEnd) {
        value_.set(event.key == Key::kHome ? min_ : max_);
      } else {
        value_.set(Moved(value_.Peek(), steps));
      }
    }
    return true;
  }

  void Paint(Painter& painter) override {
    const Theme& theme = painter.theme();
    const float travel = std::max(bounds().width - kSlot, 0.0F);
    const Rect knob = painter.Snapped(
      {.x = bounds().x + style::kToggleRingSpace + (WayOf(shown_) * travel),
       .y = bounds().y + std::max((bounds().height - kSlot) / 2, 0.0F) + style::kToggleRingSpace,
       .width = style::kSliderKnobSize,
       .height = style::kSliderKnobSize});
    // The same number of pixels above and below the track.
    const float inset =
      painter.Snapped({.height = (style::kSliderKnobSize - style::kTrackHeight) / 2}).height;
    Rect track{.x = bounds().x + style::kToggleRingSpace,
               .y = knob.y + inset,
               .width = std::max(bounds().width - (2 * style::kToggleRingSpace), 0.0F),
               .height = knob.height - (2 * inset)};
    const bool disabled = look().state == State::kDisabled;
    painter.DrawRect({.rect = track,
                      .radius = track.height / 2,
                      .fill = disabled ? theme.button_disabled : theme.track});
    track.width = std::max(knob.x + (knob.width / 2) - track.x, 0.0F);
    painter.DrawRect({.rect = track,
                      .radius = track.height / 2,
                      .fill = disabled ? theme.disabled_text : theme.ring});
    if (marks_) {
      DrawMarks(painter, track, travel);
    }
    painter.DrawRect({.rect = knob, .radius = knob.width / 2, .fill = KnobColor(theme)});
    if (look().ring) {
      painter.DrawRingAround(knob, knob.width / 2);
    }
  }

  void Describe(AccessibleNode& node) const override {
    Pressable::Describe(node);
    node.clickable = false;
    if (usable()) {
      node.value = {.now = shown_, .min = min_, .max = max_, .step = step_};
    }
  }

  bool OnAction(const AccessibleAction& action) override {
    if (action.kind != AccessibleAction::Kind::kSetValue || !usable() || std::isnan(action.value)) {
      return false;
    }
    value_.set(Nearest(action.value));
    return true;
  }

 protected:
  void OnClick() override {}

  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& /*context*/) override {
    return {.width = style::kSliderWidth, .height = kSlot};
  }
  float OnMinWidth(LayoutContext& /*context*/) override { return style::kFieldMinWidth; }

 private:
  // Whether there is a range to choose from. Not with an end that is NaN or infinite, or ends so
  // far apart that their distance is.
  bool usable() const { return std::isfinite(max_ - min_) && max_ > min_; }

  // Returns `value` within the range, and the start of it for NaN.
  double Clamped(double value) const {
    return std::isnan(value) ? min_ : std::clamp(value, min_, max_);
  }

  // Returns how far along the track `value` is, from 0 to 1.
  float WayOf(double value) const {
    return usable() ? static_cast<float>((Clamped(value) - min_) / (max_ - min_)) : 0;
  }

  double KeyStep() const { return step_ > 0 ? step_ : (max_ - min_) / kKeyParts; }

  // Returns the value `steps` of `step` above the start, computed from their number so that no
  // rounding errors add up. The end is one too, also where the steps do not come to it.
  double At(double steps, double step) const {
    if (steps <= 0) {
      return min_;
    }
    const double value = min_ + (steps * step);
    return value >= max_ - (step * kStepSlack) ? max_ : value;
  }

  // Returns the value `steps` of the keys away from `value`.
  double Moved(double value, int steps) const {
    const double step = KeyStep();
    const double from = (Clamped(value) - min_) / step;
    // From between two steps, the first one goes to the next of them.
    const double whole = steps > 0 ? std::floor(from + kStepSlack) : std::ceil(from - kStepSlack);
    return At(whole + steps, step);
  }

  // Returns the value nearest to `value` that can be chosen.
  double Nearest(double value) const {
    value = Clamped(value);
    if (step_ <= 0) {
      return value;
    }
    const double nearest = At(std::round((value - min_) / step_), step_);
    return max_ - value < std::abs(nearest - value) ? max_ : nearest;
  }

  // Draws a dot at each step and at the end. `filled` is the filled part of the track, and `travel`
  // how far the knob can move.
  void DrawMarks(Painter& painter, const Rect& filled, float travel) const {
    if (!usable() || step_ <= 0) {
      return;
    }
    // Returns whether dots `distance` of the range apart are too close, with room for rounding.
    const auto close = [&](double distance) {
      return distance / (max_ - min_) * travel < style::kSliderMarkDistance - 0.01F;
    };
    // This also limits how many there are.
    if (close(std::min(step_, max_ - min_))) {
      return;
    }
    const Theme& theme = painter.theme();
    const bool disabled = look().state == State::kDisabled;
    const Color on_track = disabled ? theme.disabled_text : theme.secondary_text;
    const Color on_filled = disabled ? theme.button_disabled : ColorOn(theme.ring);
    const float inset =
      painter.Snapped({.height = (style::kTrackHeight - style::kSliderMarkSize) / 2}).height;
    const float size = filled.height - (2 * inset);
    for (int i = 0;; ++i) {
      const double value = At(i, step_);
      // The last whole step gives way to the end.
      if (value < max_ && close(max_ - value)) {
        continue;
      }
      const float middle = bounds().x + (kSlot / 2) + (WayOf(value) * travel);
      // From a whole pixel, so that all are equally wide.
      const float left = painter.Snapped({.x = middle - (size / 2)}).x;
      painter.DrawRect({.rect = {.x = left, .y = filled.y + inset, .width = size, .height = size},
                        .radius = size / 2,
                        .fill = middle < filled.x + filled.width ? on_filled : on_track});
      if (value >= max_) {
        return;
      }
    }
  }

  // Chooses the value whose place on the track is at `x`.
  void DragTo(float x) {
    const float travel = bounds().width - kSlot;
    if (!usable() || travel <= 0) {
      return;
    }
    const float way = std::clamp((x - bounds().x - (kSlot / 2)) / travel, 0.0F, 1.0F);
    value_.set(Nearest(way >= 1 ? max_ : min_ + (static_cast<double>(way) * (max_ - min_))));
  }

  Color KnobColor(const Theme& theme) const {
    if (look().state == State::kDisabled) {
      return theme.disabled_text;
    }
    // Towards the text, so that it stands out from the background even more.
    if (dragging_) {
      return Mix(theme.ring, theme.text, 0.3F);
    }
    return look().state == State::kHovered ? Mix(theme.ring, theme.text, 0.12F) : theme.ring;
  }

  const Signal<double> value_;
  const double min_;
  const double max_;
  const double step_;  // 0 for none.
  const bool marks_;
  double shown_ = 0;  // The value within the range; 0 without one.
  bool dragging_ = false;
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> value_effect_;
};

}  // namespace

Element Slider(SliderOptions options) {
  return Element(std::make_unique<SliderWidget>(std::move(options)));
}

}  // namespace mimikit
