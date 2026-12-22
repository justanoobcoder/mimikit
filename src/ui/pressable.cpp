#include "ui/pressable.hpp"

#include <utility>

#include "ui/follow.hpp"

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
    OnClick();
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
      OnClick();
    }
    return true;
  }
  const bool clicked = !event.pressed && space_down_;
  space_down_ = event.pressed;
  Restyle();
  if (clicked) {
    OnClick();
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
  if (look != look_) {
    look_ = look;
    RequestPaint();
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
