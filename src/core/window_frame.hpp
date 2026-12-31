#ifndef MIMIKIT_CORE_WINDOW_FRAME_HPP_
#define MIMIKIT_CORE_WINDOW_FRAME_HPP_

#include <cstdint>

namespace mimikit {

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

// Some of the four edges of a window.
struct EdgeSet {
  bool top = false;
  bool bottom = false;
  bool left = false;
  bool right = false;

  bool operator==(const EdgeSet&) const = default;
};

// What the window system says about a window's frame and state.
struct WindowFrameState {
  // The app has to draw a title bar: the window system does not, and the window is not fullscreen.
  // Never for a popup.
  bool title_bar = false;
  bool active = false;  // The window is drawn as the one in use.
  bool maximized = false;
  // The edges that may be dragged to resize the window. None while it is maximized or if its
  // size is fixed, and none without `title_bar`, as the window system then looks after that.
  EdgeSet resizable{};
  // Whether `Minimize`, `ToggleMaximized` and `ShowMenu` of the window can do anything.
  // `can_maximize` is also false if the size is fixed, unless the window is maximized all the same.
  bool can_minimize = true;
  bool can_maximize = true;
  bool has_menu = true;

  bool operator==(const WindowFrameState&) const = default;
};

}  // namespace mimikit

#endif  // MIMIKIT_CORE_WINDOW_FRAME_HPP_
