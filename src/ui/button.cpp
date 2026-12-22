#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/follow.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

class ButtonWidget : public Widget {
 public:
  explicit ButtonWidget(ButtonOptions options)
      : Widget(Role::kButton), on_click_(std::move(options.on_click)) {
    Append(Text(std::move(options.label)).Take());
    Follow(disabled_effect_, std::move(options.disabled),
           [this](bool disabled) { SetDisabled(disabled); });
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
    if (event.pressed && HasCommandModifier(event.modifiers)) {
      return false;
    }
    if (event.repeated) {
      return true;  // A held key clicks once, and does not arm a button that got the focus.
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
    const Theme& theme = painter.theme();
    painter.DrawRect({.rect = bounds(),
                      .radius = style::kButtonRadius,
                      .fill = Fill(theme),
                      .border_width = look_.ring ? style::kRingWidth : 0,
                      .border_color = theme.ring});
    const Color outer = painter.text_color();
    if (look_.state == State::kDisabled) {
      painter.set_text_color(theme.disabled_text);
    }
    Widget::Paint(painter);
    painter.set_text_color(outer);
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
  enum class State : uint8_t { kNormal, kHovered, kPressed, kDisabled };

  struct Look {
    State state = State::kNormal;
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
      return {.state = State::kDisabled};
    }
    State state = hovered_ ? State::kHovered : State::kNormal;
    if (space_down_ || (armed_ && hovered_)) {
      state = State::kPressed;
    }
    return {.state = state, .ring = ring_};
  }

  Color Fill(const Theme& theme) const {
    switch (look_.state) {
      case State::kNormal:
        break;
      case State::kHovered:
        return theme.button_hovered;
      case State::kPressed:
        return theme.button_pressed;
      case State::kDisabled:
        return theme.button_disabled;
    }
    return theme.button;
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
  Look look_;
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> disabled_effect_;
};

}  // namespace

Element Button(ButtonOptions options) {
  return Element(std::make_unique<ButtonWidget>(std::move(options)));
}

}  // namespace mimikit
