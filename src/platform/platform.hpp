#ifndef MIMIKIT_PLATFORM_PLATFORM_HPP_
#define MIMIKIT_PLATFORM_PLATFORM_HPP_

#include <expected>
#include <functional>
#include <memory>
#include <string>

#include "core/input.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "renderer/renderer.hpp"
#include "scene/frame.hpp"

namespace mimikit {

struct PlatformWindowOptions {
  std::string app_id{};
  std::string title{};
  Size size{};  // Used when the platform lets the window choose.
};

struct WindowMetrics {
  Size size{};
  PixelSize pixel_size{};
  float scale = 1;

  bool operator==(const WindowMetrics&) const = default;
};

// Receives a window's events, on the UI thread.
class WindowDelegate {
 public:
  WindowDelegate() = default;
  WindowDelegate(const WindowDelegate&) = delete;
  WindowDelegate& operator=(const WindowDelegate&) = delete;
  virtual ~WindowDelegate() = default;

  // The window needs a new frame with these metrics. The first call means it may start drawing.
  // Also called when the metrics are unchanged but the platform waits for a frame.
  virtual void OnConfigure(const WindowMetrics& metrics) = 0;

  // The previous frame was shown, so drawing another one makes sense. Not called while the window
  // is hidden.
  virtual void OnFrameDone() = 0;

  virtual void OnCloseRequested() = 0;

  // Input, in the order it happened. Never before the first `OnConfigure`.
  virtual void OnPointer(const PointerEvent& event) = 0;
  virtual void OnScroll(const ScrollEvent& event) = 0;
  // Only while the window has the keyboard focus.
  virtual void OnKey(const KeyEvent& event) = 0;
  // The window got or lost the keyboard focus. Keys held down at that moment send no release.
  virtual void OnFocusChange(bool focused) = 0;
};

// A top-level window. Belongs to the UI thread.
class PlatformWindow {
 public:
  PlatformWindow() = default;
  PlatformWindow(const PlatformWindow&) = delete;
  PlatformWindow& operator=(const PlatformWindow&) = delete;
  virtual ~PlatformWindow() = default;

  virtual NativeSurface native_surface() const = 0;

  // Stops calling the delegate, which may then be destroyed before the window.
  virtual void DetachDelegate() = 0;

  // The shape of the pointer over this window, now if it is there and every time it comes back.
  // kDefault until told.
  virtual void SetCursor(CursorShape shape) = 0;

  // Only after the first `OnConfigure`. Captures the surface state that belongs to a frame drawn
  // for the metrics last sent to `OnConfigure`. The render thread runs the result right before it
  // presents that frame, in the order the frames were prepared; the window must still exist then.
  // `OnFrameDone` follows once the frame was shown.
  virtual std::move_only_function<void()> PrepareCommit() = 0;
};

// The connection to the window system and its event loop. Belongs to the UI thread, except `Post`.
class Platform {
 public:
  Platform() = default;
  Platform(const Platform&) = delete;
  Platform& operator=(const Platform&) = delete;
  virtual ~Platform() = default;

  // `delegate` must live until the window is destroyed or `DetachDelegate` was called. It is not
  // called before this returns.
  virtual std::expected<std::unique_ptr<PlatformWindow>, Error> CreateWindow(
    const PlatformWindowOptions& options, WindowDelegate* delegate) = 0;

  // Handles events until `Quit`. Fails if the connection to the window system is lost.
  virtual std::expected<void, Error> Run() = 0;

  virtual void Quit() = 0;

  // Runs `task` on the UI thread, in the order posted. Callable from any thread. Tasks still
  // waiting when the platform is destroyed are dropped.
  virtual void Post(std::move_only_function<void()> task) = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_PLATFORM_HPP_
