#ifndef MIMIKIT_CORE_INPUT_HPP_
#define MIMIKIT_CORE_INPUT_HPP_

#include <cstdint>

#include "mimikit/geometry.hpp"

namespace mimikit {

// Input events as every platform reports them. Positions are logical pixels in the window.

enum class PointerKind : uint8_t { kMouse, kTouch, kPen };

enum class PointerAction : uint8_t {
  kMove,  // Also sent when the pointer enters the window.
  kPress,
  kRelease,
  kLeave,  // The pointer left the window, or the platform took it away: a press ends without a
           // click.
};

enum class PointerButton : uint8_t { kNone, kPrimary, kSecondary, kMiddle, kOther };

struct PointerEvent {
  PointerKind kind = PointerKind::kMouse;
  int32_t id = 0;  // Tells fingers apart; 0 for the mouse.
  PointerAction action = PointerAction::kMove;
  Point position{};                             // Meaningless for `kLeave`.
  PointerButton button = PointerButton::kNone;  // Only for `kPress` and `kRelease`.
};

struct ScrollEvent {
  Point position{};  // Of the pointer.
  // How far to move the view over the content, in logical pixels: positive shows what is further
  // right or down.
  Point delta{};
};

struct KeyModifiers {
  bool shift = false;
  bool control = false;
  bool alt = false;
  bool super = false;

  bool operator==(const KeyModifiers&) const = default;
};

// Whether a modifier is held that makes a key a shortcut, which widgets leave alone: any but shift.
constexpr bool HasCommandModifier(const KeyModifiers& held) {
  return held.control || held.alt || held.super;
}

// The keys that widgets act on, after the keyboard layout was applied.
enum class Key : uint8_t {
  kUnknown,
  kTab,  // With shift too, where some layouts have a symbol of its own.
  kEnter,
  kSpace,
  kEscape,
  kLeft,
  kRight,
  kUp,
  kDown,
  kHome,
  kEnd,
  kPageUp,
  kPageDown,
};

struct KeyEvent {
  Key key = Key::kUnknown;
  KeyModifiers modifiers{};
  bool pressed = true;
};

}  // namespace mimikit

#endif  // MIMIKIT_CORE_INPUT_HPP_
