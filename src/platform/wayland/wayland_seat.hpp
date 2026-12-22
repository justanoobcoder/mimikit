#ifndef MIMIKIT_PLATFORM_WAYLAND_WAYLAND_SEAT_HPP_
#define MIMIKIT_PLATFORM_WAYLAND_WAYLAND_SEAT_HPP_

#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include <wayland-client.h>

#include "core/input.hpp"
#include "mimikit/geometry.hpp"
#include "platform/wayland/proxy.hpp"
#include "platform/wayland/xkb_keyboard.hpp"

namespace mimikit {

class WaylandWindow;

// The pointer and keyboard of the first wl_seat, whose events it passes on to the windows'
// delegates. Belongs to the UI thread.
class WaylandSeat {
 public:
  WaylandSeat() = default;
  WaylandSeat(const WaylandSeat&) = delete;
  WaylandSeat& operator=(const WaylandSeat&) = delete;
  ~WaylandSeat() = default;

  // Binds the wl_seat global, unless one is bound already.
  void Bind(wl_registry* registry, uint32_t name, uint32_t version);

  // Without it the pointer's cursor is not set. Not owned; must outlive the seat.
  void set_cursor_shape_manager(wp_cursor_shape_manager_v1* manager) {
    cursor_shape_manager_ = manager;
  }

  // Events of `surface` go to `window` until it is removed, which it must be before it dies.
  void AddWindow(const wl_surface* surface, WaylandWindow* window);
  void RemoveWindow(const WaylandWindow* window);

 private:
  // An event that waits for the end of its wl_pointer.frame.
  struct Pending {
    WaylandWindow* window = nullptr;
    PointerEvent event{};
  };

  // What one frame said about one scroll axis.
  struct Axis {
    float value = 0;               // Logical pixels of continuous scrolling.
    std::optional<float> notches;  // Of a wheel; `value` repeats them in another unit.
  };

  static void HandleCapabilities(void* data, wl_seat* seat, uint32_t capabilities);
  static void HandleName(void* /*data*/, wl_seat* /*seat*/, const char* /*name*/) {}

  static void HandlePointerEnter(void* data, wl_pointer* pointer, uint32_t serial,
                                 wl_surface* surface, wl_fixed_t x, wl_fixed_t y);
  static void HandlePointerLeave(void* data, wl_pointer* pointer, uint32_t serial,
                                 wl_surface* surface);
  static void HandleMotion(void* data, wl_pointer* pointer, uint32_t time, wl_fixed_t x,
                           wl_fixed_t y);
  static void HandleButton(void* data, wl_pointer* pointer, uint32_t serial, uint32_t time,
                           uint32_t button, uint32_t state);
  static void HandleAxis(void* data, wl_pointer* pointer, uint32_t time, uint32_t axis,
                         wl_fixed_t value);
  static void HandleFrame(void* data, wl_pointer* pointer);
  static void HandleAxisSource(void* /*data*/, wl_pointer* /*pointer*/, uint32_t /*source*/) {}
  static void HandleAxisStop(void* /*data*/, wl_pointer* /*pointer*/, uint32_t /*time*/,
                             uint32_t /*axis*/) {}
  static void HandleAxisDiscrete(void* data, wl_pointer* pointer, uint32_t axis, int32_t discrete);
  static void HandleAxisValue120(void* data, wl_pointer* pointer, uint32_t axis, int32_t value);

  static void HandleKeymap(void* data, wl_keyboard* keyboard, uint32_t format, int32_t fd,
                           uint32_t size);
  static void HandleKeyboardEnter(void* data, wl_keyboard* keyboard, uint32_t serial,
                                  wl_surface* surface, wl_array* keys);
  static void HandleKeyboardLeave(void* data, wl_keyboard* keyboard, uint32_t serial,
                                  wl_surface* surface);
  static void HandleKey(void* data, wl_keyboard* keyboard, uint32_t serial, uint32_t time,
                        uint32_t key, uint32_t state);
  static void HandleModifiers(void* data, wl_keyboard* keyboard, uint32_t serial,
                              uint32_t depressed, uint32_t latched, uint32_t locked,
                              uint32_t group);
  static void HandleRepeatInfo(void* /*data*/, wl_keyboard* /*keyboard*/, int32_t /*rate*/,
                               int32_t /*delay*/) {}

  void AddPointer();
  void RemovePointer();
  void AddKeyboard();
  void RemoveKeyboard();

  // Null for a surface that is null, as for one destroyed by this client, or not a window's.
  WaylandWindow* Find(const wl_surface* surface) const;
  // Queues `event` for the window under the pointer, if any.
  void Queue(PointerEvent event);
  void Scroll(uint32_t axis, float value, std::optional<float> notches);
  // Ends an event of a wl_pointer too old to send frames.
  void FinishUnframed();
  // Delivers what the frame collected.
  void Flush();
  // Takes the keyboard focus from the window that has it.
  void Unfocus();

  Proxy<wl_seat> seat_;
  wp_cursor_shape_manager_v1* cursor_shape_manager_ = nullptr;
  std::vector<std::pair<const wl_surface*, WaylandWindow*>> windows_;

  Proxy<wl_pointer> pointer_;
  Proxy<wp_cursor_shape_device_v1> cursor_shape_;  // Of `pointer_`.
  WaylandWindow* pointer_focus_ = nullptr;
  Point position_{};  // Of the pointer in `pointer_focus_`.
  std::vector<Pending> pending_;
  WaylandWindow* scroll_window_ = nullptr;  // Null while the frame has not scrolled.
  std::array<Axis, 2> axes_{};              // Indexed by wl_pointer.axis.

  Proxy<wl_keyboard> keyboard_;
  XkbKeyboard xkb_;
  WaylandWindow* keyboard_focus_ = nullptr;
  // The evdev codes of the keys pressed since the focus came, which may be released, and what each
  // was pressed as.
  std::vector<std::pair<uint32_t, Key>> pressed_;
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_WAYLAND_WAYLAND_SEAT_HPP_
