#include "ui/pressable.hpp"

#include <utility>

#include "ui/follow.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"

namespace mimikit {

Pressable::Pressable(Role role, Prop<bool> disabled) : Widget(role) {
  Follow(disabled_effect_, std::move(disabled), [this](bool value) { SetDisabled(value); });
}

void Pressable::OnPointer(const PointerEvent& event) {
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
    ClickWith(event.modifiers);
  }
}

bool Pressable::OnKey(const KeyEvent& event) {
  const bool enter = event.key == Key::kEnter && clicks_on_enter();
  if (disabled_ || (!enter && event.key != Key::kSpace)) {
    return false;
  }
  if (event.pressed && HasCommandModifier(event.modifiers)) {
    return false;
  }
  if (event.repeated) {
    return true;  // A held key clicks once, and does not arm a widget that got the focus.
  }
  if (enter) {
    if (event.pressed) {
      ClickWith(event.modifiers);
    }
    return true;
  }
  const bool clicked = !event.pressed && space_down_;
  space_down_ = event.pressed;
  Restyle();
  if (clicked) {
    ClickWith({.shift = event.modifiers.shift});  // Others may be held by the release.
  }
  return true;
}

void Pressable::OnHover(bool hovered) {
  hovered_ = hovered;
  Restyle();
}

void Pressable::OnFocusChange(bool focused, bool ring) {
  ring_ = ring;
  space_down_ = space_down_ && focused;
  Restyle();
}

void Pressable::OnKeysLost() {
  space_down_ = false;
  Restyle();
}

void Pressable::Describe(AccessibleNode& node) const {
  node.name = name_.text();
  node.states.disabled = disabled_;
  node.clickable = true;
}

bool Pressable::OnAction(const AccessibleAction& action) {
  if (action.kind != AccessibleAction::Kind::kClick) {
    return false;
  }
  ClickWith({});
  return true;
}

void Pressable::PaintBehind(Painter& painter, State state) const {
  const Theme& theme = painter.theme();
  if (!look_.ring && state != State::kHovered && state != State::kPressed) {
    return;
  }
  RoundedRect rect{.rect = bounds(),
                   .radius = style::kButtonRadius,
                   .border_width = look_.ring ? style::kRingWidth : 0,
                   .border_color = theme.ring};
  if (state == State::kHovered) {
    rect.fill = theme.button_hovered;
  } else if (state == State::kPressed) {
    rect.fill = theme.button_pressed;
  }
  painter.DrawRect(rect);
}

void Pressable::ClickWith(const KeyModifiers& held) {
  click_ = {.shift = held.shift, .control = held.control};
  OnClick();
}

Pressable::Look Pressable::CurrentLook() const {
  if (disabled_) {
    return {.state = State::kDisabled};
  }
  State state = hovered_ ? State::kHovered : State::kNormal;
  if (space_down_ || (armed_ && hovered_)) {
    state = State::kPressed;
  }
  return {.state = state, .ring = ring_};
}

void Pressable::Restyle() {
  const Look look = CurrentLook();
  if (look == look_) {
    return;
  }
  const bool pressed = look.state == State::kPressed;
  const bool was_pressed = look_.state == State::kPressed;
  look_ = look;
  RequestPaint();
  if (pressed != was_pressed) {
    OnPressChange(pressed);
  }
}

void Pressable::SetDisabled(bool disabled) {
  disabled_ = disabled;
  if (disabled_) {
    DropInput();
  }
  Restyle();
}

}  // namespace mimikit
