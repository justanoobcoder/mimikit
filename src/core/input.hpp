#ifndef MIMIKIT_CORE_INPUT_HPP_
#define MIMIKIT_CORE_INPUT_HPP_

#include <cstdint>
#include <string>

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

struct PointerEvent {
  PointerKind kind = PointerKind::kMouse;
  int32_t id = 0;  // Tells fingers apart; 0 for the mouse.
  PointerAction action = PointerAction::kMove;
  Point position{};                             // Meaningless for `kLeave`.
  PointerButton button = PointerButton::kNone;  // Only for `kPress` and `kRelease`.
  KeyModifiers modifiers{};                     // Held at the time, as far as the platform knows.
  // Only for `kPress`: which press in a row this is, 1 for a single click, 2 for a double one.
  int clicks = 0;
};

struct ScrollEvent {
  Point position{};  // Of the pointer.
  // How far to move the view over the content, in logical pixels: positive shows what is further
  // right or down.
  Point delta{};
  // It comes from a wheel, in notches, and the view glides there. Else it follows the fingers.
  bool wheel = false;
  // It comes from fingers on a touchpad, and an event that is `lifted` will tell when they leave
  // it, unless the pointer leaves the window before.
  bool fingers = false;
  // The fingers left the touchpad just now.
  bool lifted = false;
  // How fast the fingers moved when they left the touchpad just now, in logical pixels per second.
  // The view goes on from there. Zero in all other events.
  Point velocity{};
};

// Where text is copied to and pasted from.
enum class ClipboardKind : uint8_t {
  kClipboard,  // Of Copy and Paste.
  kPrimary,  // The text selected last, which the middle button pastes, where there is such a thing.
};

// What the pointer looks like.
enum class CursorShape : uint8_t {
  kDefault,  // The arrow.
  kText,     // Over text that can be selected or edited.
  kPointer,  // The hand, over what a click acts on.
  kGrab,     // The open hand, over what can be dragged.
  kGrabbing,
  // Over an edge or a corner that resizes a window when dragged.
  kResizeHorizontal,    // The left and right edges.
  kResizeVertical,      // The top and bottom edges.
  kResizeDiagonalDown,  // The top left and bottom right corners.
  kResizeDiagonalUp,    // The top right and bottom left corners.
};

// The edge or corner of a window that a resize drags.
enum class WindowEdge : uint8_t {
  kTop,
  kBottom,
  kLeft,
  kRight,
  kTopLeft,
  kTopRight,
  kBottomLeft,
  kBottomRight,
};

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
  kBackspace,
  kDelete,
  // The keys that ask for a context menu: the Menu key, and F10 with shift.
  kMenu,
  kF10,
  // The letters of the shortcuts in text fields, in either case.
  kA,
  kC,
  kV,
  kX,
  kY,
  kZ,
};

struct KeyEvent {
  Key key = Key::kUnknown;
  KeyModifiers modifiers{};
  bool pressed = true;
  // The UTF-8 that the press types. Empty for a release, for a key that types a control character
  // or nothing, and while `HasCommandModifier`.
  std::string text{};
  // What a shortcut calls the key that is pressed, whatever is held with it: the UTF-8 it types
  // without a command modifier, letters in lower case, or "F1" to "F12". Empty for a release and
  // for all other keys, such as a modifier, or Enter and Delete, which a shortcut knows by `key`.
  std::string symbol{};
  bool repeated = false;  // A press of a key that is being held down.
};

}  // namespace mimikit

#endif  // MIMIKIT_CORE_INPUT_HPP_
