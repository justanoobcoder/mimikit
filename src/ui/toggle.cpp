// Checkbox and Switch: a box or pill that shows a bool, with a label beside it.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/follow.hpp"
#include "ui/pressable.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/transition.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// How long the knob of a switch takes from one side to the other.
constexpr std::chrono::milliseconds kSlideTime{120};

class ToggleWidget : public Pressable {
 public:
  ToggleWidget(Role role, Size indicator, const Signal<bool>& value, Prop<std::string> label,
               Prop<bool> disabled, Prop<std::string> accessible_name)
      : Pressable(role, std::move(disabled)), indicator_(indicator), value_(value) {
    FollowName(std::move(accessible_name));
    Append(Text(std::move(label)).Take());
    Follow(value_effect_, Prop<bool>(value_), [this](bool on) {
      if (on != on_) {
        on_ = on;
        RequestPaint();
      }
    });
  }

  void Paint(Painter& painter) override {
    const Theme& theme = painter.theme();
    // Snapped before anything is placed in it, as strokes are not moved to pixels.
    const Rect indicator = painter.Snapped({.x = bounds().x + style::kToggleRingSpace,
                                            .y = bounds().y + indicator_y_,
                                            .width = indicator_.width,
                                            .height = indicator_.height});
    PaintIndicator(painter, indicator);
    if (look().ring) {
      painter.DrawRingAround(indicator, Radius());
    }
    const Color outer = painter.text_color();
    if (look().state == State::kDisabled) {
      painter.set_text_color(theme.disabled_text);
    }
    Widget::Paint(painter);
    painter.set_text_color(outer);
  }

  void Describe(AccessibleNode& node) const override {
    Pressable::Describe(node);
    node.states.checkable = true;
    node.states.checked = on_;
  }

 protected:
  void OnClick() override { value_.set(!value_.Peek()); }

  bool on() const { return on_; }
  // Of the corners of the box or pill.
  virtual float Radius() const = 0;
  virtual void PaintIndicator(Painter& painter, const Rect& rect) = 0;

  // The fill of the box or pill while the value is true.
  Color OnFill(const Theme& theme) const {
    switch (look().state) {
      case State::kNormal:
        break;
      case State::kHovered:
        return theme.accent_hovered;
      case State::kPressed:
        return theme.accent_pressed;
      case State::kDisabled:
        return theme.disabled_text;
    }
    return theme.accent;
  }

  // The box or pill while the value is true, `part` as strong. Its fill gets darker under the
  // pointer, and with a dark theme it needs a frame then to show on what is behind it.
  RoundedRect OnRect(const Theme& theme, const Rect& rect, float part) const {
    const bool framed = look().state == State::kHovered || look().state == State::kPressed;
    return {.rect = rect,
            .radius = Radius(),
            .fill = Faded(OnFill(theme), part),
            .border_width = framed ? style::kFieldBorderWidth : 0,
            .border_color = Faded(theme.ring, part)};
  }

  // The box or pill while the value is false.
  RoundedRect OffRect(const Theme& theme, const Rect& rect) const {
    Color fill = theme.field;
    if (look().state == State::kHovered) {
      fill = theme.button_hovered;
    } else if (look().state == State::kPressed) {
      fill = theme.button_pressed;
    } else if (look().state == State::kDisabled) {
      fill = theme.button_disabled;
    }
    return {.rect = rect,
            .radius = Radius(),
            .fill = fill,
            .border_width = style::kFieldBorderWidth,
            .border_color = FrameColor(theme, false, look().state == State::kDisabled)};
  }

  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    return LayOut(constraints.max, context).size;
  }

  // The box or pill and the longest word of the label.
  float OnMinWidth(LayoutContext& context) override {
    const float label = children()[0]->MinWidth(context);
    return label > 0 ? LabelX() + label : indicator_.width + (2 * style::kToggleRingSpace);
  }

  // Puts the box and the label in the middle of the height.
  void OnArrange(LayoutContext& context) override {
    const Placement placement =
      LayOut({.width = bounds().width, .height = bounds().height}, context);
    const float top = bounds().y + std::max((bounds().height - placement.size.height) / 2, 0.0F);
    indicator_y_ = top - bounds().y + placement.indicator_y;
    children()[0]->Arrange({.x = bounds().x + LabelX(),
                            .y = top + placement.label_y,
                            .width = placement.label.width,
                            .height = placement.label.height},
                           context);
  }

 private:
  // Where the parts go, relative to the top left corner of the content.
  struct Placement {
    Size size{};
    Size label{};
    float indicator_y = 0;
    float label_y = 0;
  };

  float LabelX() const {
    return indicator_.width + (2 * style::kToggleRingSpace) + style::kToggleLabelGap;
  }

  Placement LayOut(Size max, LayoutContext& context) const {
    const Widget& text = *children()[0];
    const Size label = children()[0]->Measure(
      {.max = {.width = std::max(max.width - LabelX(), 0.0F), .height = max.height}}, context);
    const Size slot{.width = indicator_.width + (2 * style::kToggleRingSpace),
                    .height = indicator_.height + (2 * style::kToggleRingSpace)};
    // An empty label has no width.
    if (label.width <= 0) {
      return {.size = slot, .indicator_y = style::kToggleRingSpace};
    }
    // The box or pill is centred on the first line.
    const float line = text.line_height();
    const float label_y = std::max((slot.height - line) / 2, 0.0F);
    const float slot_y = std::max((line - slot.height) / 2, 0.0F);
    return {.size = {.width = LabelX() + label.width,
                     .height = std::max(label.height + (2 * label_y), slot_y + slot.height)},
            .label = label,
            .indicator_y = slot_y + style::kToggleRingSpace,
            .label_y = label_y};
  }

  const Size indicator_;
  const Signal<bool> value_;
  bool on_ = false;
  float indicator_y_ = 0;  // Below the top of bounds().
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> value_effect_;
};

class CheckboxWidget final : public ToggleWidget {
 public:
  explicit CheckboxWidget(CheckboxOptions options)
      : ToggleWidget(Role::kCheckbox,
                     {.width = style::kCheckboxSize, .height = style::kCheckboxSize},
                     options.checked, std::move(options.label), std::move(options.disabled),
                     std::move(options.accessible_name)) {
    Follow(mixed_effect_, std::move(options.mixed), [this](bool mixed) {
      if (mixed != mixed_) {
        mixed_ = mixed;
        RequestPaint();
      }
    });
  }

  void Describe(AccessibleNode& node) const override {
    ToggleWidget::Describe(node);
    node.states.mixed = mixed_;
    node.states.checked = node.states.checked && !mixed_;
  }

 protected:
  float Radius() const override { return style::kCheckboxRadius; }

  void PaintIndicator(Painter& painter, const Rect& rect) override {
    const Theme& theme = painter.theme();
    if (!on() && !mixed_) {
      painter.DrawRect(OffRect(theme, rect));
      return;
    }
    painter.DrawRect(OnRect(theme, rect, 1));
    const Color mark = look().state == State::kDisabled ? theme.button_disabled : theme.on_accent;
    // The tick or the dash, in parts of the box.
    const auto at = [&rect](float x, float y) {
      return Point{.x = rect.x + (rect.width * x), .y = rect.y + (rect.height * y)};
    };
    if (mixed_) {
      painter.DrawStroke({.from = at(0.25F, 0.50F),
                          .to = at(0.75F, 0.50F),
                          .width = style::kTickWidth,
                          .color = mark});
      return;
    }
    const Point corner = at(0.42F, 0.70F);
    painter.DrawStroke(
      {.from = at(0.22F, 0.50F), .to = corner, .width = style::kTickWidth, .color = mark});
    painter.DrawStroke(
      {.from = corner, .to = at(0.78F, 0.32F), .width = style::kTickWidth, .color = mark});
  }

 private:
  bool mixed_ = false;
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> mixed_effect_;
};

class SwitchWidget final : public ToggleWidget {
 public:
  explicit SwitchWidget(SwitchOptions options)
      : ToggleWidget(Role::kSwitch, {.width = style::kSwitchWidth, .height = style::kSwitchHeight},
                     options.on, std::move(options.label), std::move(options.disabled),
                     std::move(options.accessible_name)) {
    // From the change on, not from the next paint: a switch out of view is then where it belongs
    // once it is seen.
    Follow(knob_effect_, Prop<bool>(options.on), [this](bool on) { Slide(knob_, on ? 1 : 0); });
  }

 protected:
  float Radius() const override { return style::kSwitchHeight / 2; }

  void PaintIndicator(Painter& painter, const Rect& rect) override {
    const Theme& theme = painter.theme();
    const bool disabled = look().state == State::kDisabled;
    if (!std::exchange(painted_, true)) {
      knob_.Jump(on() ? 1 : 0);
    }
    // How far the knob is from off to on.
    const float way = knob_.At(painter.now());
    if (knob_.IsMoving(painter.now())) {
      RequestPaint();
    }
    if (way < 1) {
      painter.DrawRect(OffRect(theme, rect));
    }
    if (way > 0) {
      painter.DrawRect(OnRect(theme, rect, way));
    }
    const Color off_knob = disabled ? theme.disabled_text : theme.placeholder;
    const Color on_knob = disabled ? theme.button_disabled : theme.knob;
    // The same number of pixels on every side of the knob, so that it stays in the middle.
    const Rect inset =
      painter.Snapped({.width = style::kSwitchKnobInset, .height = style::kSwitchKnobInset});
    const float side = rect.height - (2 * inset.height);
    const float x =
      std::lerp(rect.x + inset.height, rect.x + rect.width - inset.height - side, way);
    painter.DrawRect({.rect = {.x = x, .y = rect.y + inset.height, .width = side, .height = side},
                      .radius = side / 2,
                      .fill = Mix(off_knob, on_knob, way)});
  }

 private:
  Transition knob_{kSlideTime};
  bool painted_ = false;  // The first paint shows the value as it is.
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> knob_effect_;
};

}  // namespace

Element Checkbox(CheckboxOptions options) {
  return Element(std::make_unique<CheckboxWidget>(std::move(options)));
}

Element Switch(SwitchOptions options) {
  return Element(std::make_unique<SwitchWidget>(std::move(options)));
}

}  // namespace mimikit
