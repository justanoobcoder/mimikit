#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

Prop<Color> LabelColor(const Prop<bool>& disabled) {
  const auto color = [](bool off) { return off ? style::kDisabledTextColor : style::kTextColor; };
  if (disabled.is_constant()) {
    return color(disabled.get());
  }
  return [disabled, color] { return color(disabled.get()); };
}

class ButtonWidget : public Widget {
 public:
  explicit ButtonWidget(ButtonOptions options)
      : Widget(Role::kButton), on_click_(std::move(options.on_click)) {
    Append(Text(std::move(options.label), {.color = LabelColor(options.disabled)}).Take());
    if (options.disabled.is_constant()) {
      SetDisabled(options.disabled.get());
    } else {
      disabled_effect_.emplace(
        [this, disabled = std::move(options.disabled)] { SetDisabled(disabled.get()); });
    }
  }

  bool focusable() const override { return !disabled_; }

  // The label does not take the pointer.
  Widget* HitTest(Point point) override { return Contains(bounds(), point) ? this : nullptr; }

  void OnPointer(const PointerEvent& event) override {
    const bool primary = event.button == PointerButton::kPrimary;
    bool clicked = false;
    if (event.action == PointerAction::kPress && primary) {
      armed_ = !disabled_;
    } else if (event.action == PointerAction::kRelease && primary) {
      // The Root has moved the hover to where the release is.
      clicked = armed_ && hovered_;
      armed_ = false;
    } else if (event.action == PointerAction::kLeave) {
      armed_ = false;
    }
    Restyle();
    if (clicked) {
      Click();
    }
  }

  bool OnKey(const KeyEvent& event) override {
    if (disabled_ || (event.key != Key::kEnter && event.key != Key::kSpace)) {
      return false;
    }
    const KeyModifiers& held = event.modifiers;
    if (event.pressed && (held.control || held.alt || held.super)) {
      return false;
    }
    if (event.key == Key::kEnter) {
      if (event.pressed) {
        Click();
      }
      return true;
    }
    const bool clicked = !event.pressed && space_down_;
    space_down_ = event.pressed;
    Restyle();
    if (clicked) {
      Click();
    }
    return true;
  }

  void OnHover(bool hovered) override {
    hovered_ = hovered;
    Restyle();
  }

  void OnFocusChange(bool focused, bool ring) override {
    ring_ = ring;
    space_down_ = space_down_ && focused;
    Restyle();
  }

  void Paint(Painter& painter) override {
    painter.DrawRect({.rect = bounds(),
                      .radius = style::kButtonRadius,
                      .fill = look_.fill,
                      .border_width = look_.ring ? style::kRingWidth : 0,
                      .border_color = style::kRingColor});
    Widget::Paint(painter);
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    const Size label = MeasureLabel(constraints.max, context);
    return {.width = label.width + (2 * style::kButtonPaddingX),
            .height = label.height + (2 * style::kButtonPaddingY)};
  }

  // Puts the label in the middle.
  void OnArrange(LayoutContext& context) override {
    const Size label = MeasureLabel({.width = bounds().width, .height = bounds().height}, context);
    children()[0]->Arrange({.x = bounds().x + ((bounds().width - label.width) / 2),
                            .y = bounds().y + ((bounds().height - label.height) / 2),
                            .width = label.width,
                            .height = label.height},
                           context);
  }

 private:
  struct Look {
    Color fill{};
    bool ring = false;

    bool operator==(const Look&) const = default;
  };

  // Returns the size of the label in a button of at most `max`.
  Size MeasureLabel(Size max, LayoutContext& context) const {
    return children()[0]->Measure(
      {.max = {.width = std::max(max.width - (2 * style::kButtonPaddingX), 0.0F),
               .height = std::max(max.height - (2 * style::kButtonPaddingY), 0.0F)}},
      context);
  }

  Look CurrentLook() const {
    if (disabled_) {
      return {.fill = style::kButtonDisabledColor};
    }
    Color fill = hovered_ ? style::kButtonHoveredColor : style::kButtonColor;
    if (space_down_ || (armed_ && hovered_)) {
      fill = style::kButtonPressedColor;
    }
    return {.fill = fill, .ring = ring_};
  }

  // Asks for a repaint if the button no longer looks as it did.
  void Restyle() {
    const Look look = CurrentLook();
    if (look != look_) {
      look_ = look;
      RequestPaint();
    }
  }

  void SetDisabled(bool disabled) {
    disabled_ = disabled;
    if (disabled_) {
      DropInput();
    }
    Restyle();
  }

  // May destroy the button through signals, though only after the handler returned.
  void Click() const {
    if (on_click_) {
      on_click_();
    }
  }

  const std::function<void()> on_click_;
  bool disabled_ = false;
  bool hovered_ = false;
  bool armed_ = false;  // The primary pointer button went down on it.
  bool space_down_ = false;
  bool ring_ = false;
  Look look_{.fill = style::kButtonColor};
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> disabled_effect_;
};

}  // namespace

Element Button(ButtonOptions options) {
  return Element(std::make_unique<ButtonWidget>(std::move(options)));
}

}  // namespace mimikit
