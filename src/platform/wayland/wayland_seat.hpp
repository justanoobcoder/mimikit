#ifndef MIMIKIT_PLATFORM_WAYLAND_WAYLAND_SEAT_HPP_
#define MIMIKIT_PLATFORM_WAYLAND_WAYLAND_SEAT_HPP_

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include <wayland-client.h>

#include "core/input.hpp"
#include "mimikit/geometry.hpp"
#include "platform/wayland/proxy.hpp"
#include "platform/wayland/wayland_text_input.hpp"
#include "platform/wayland/xkb_keyboard.hpp"

namespace mimikit {

class WaylandWindow;

// The place in a surface that an event names.
Point ToPoint(wl_fixed_t x, wl_fixed_t y);

// The pointer and keyboard of one wl_seat at a time, whose events it passes on to the windows'
// delegates. Belongs to the UI thread.
class WaylandSeat {
 public:
  using Clock = std::chrono::steady_clock;

  WaylandSeat() = default;
  WaylandSeat(const WaylandSeat&) = delete;
  WaylandSeat& operator=(const WaylandSeat&) = delete;
  ~WaylandSeat() = default;

  // Binds the wl_seat global, unless one is bound already.
  void Bind(wl_registry* registry, uint32_t name, uint32_t version);
  // Drops the seat, whose global is gone, with all that belongs to it. The windows see the pointer
  // leave and lose the focus and the input method. `Bind` may then take another one.
  void Unbind();

  // Without it the pointer's cursor is not set. Not owned; must outlive the seat.
  void set_cursor_shape_manager(wp_cursor_shape_manager_v1* manager) {
    cursor_shape_manager_ = manager;
  }

  // Without it there are no input methods. Not owned; must outlive the seat.
  void set_text_input_manager(zwp_text_input_manager_v3* manager);

  // The text input of the windows, which tells input methods about the focused text field.
  WaylandTextInput& text_input() { return text_input_; }

  // The bound wl_seat, or null.
  wl_seat* proxy() const { return seat_.get(); }

  // The serial of the latest key press, button press or keyboard enter, which requests made in
  // response to input carry. 0 before the first.
  uint32_t input_serial() const { return input_serial_; }

  // The serial of the latest button press, which a move, a resize or a window menu carries. Not
  // that of a key: compositors start a drag only from a press that holds the pointer. 0 before the
  // first.
  uint32_t button_serial() const { return button_serial_; }
  // The window that has the keyboard, else the one that the pointer is over, or null.
  const WaylandWindow* focused() const {
    return keyboard_focus_ != nullptr ? keyboard_focus_ : pointer_focus_;
  }
  // The next press is the first of its row, whenever and wherever it comes: the last one was used
  // for something else than a click.
  void EndClicks() { last_click_ = {}; }

  // Gives `popup`, the window `window` of `parent`, the keyboard until the compositor closes it,
  // if that may be asked for: after a press of a key or a button, and only for a popup of a
  // toplevel, or of the popup that got it last. The compositor ends the app otherwise. Before the
  // popup's first commit.
  void GrabPopup(xdg_popup* popup, const WaylandWindow* window, const WaylandWindow* parent);
  // The popup of `window` has the keyboard no more. `RemoveWindow` does this too.
  void EndGrab(const WaylandWindow* window);

  // Events of `surface` go to `window` until it is removed, which it must be before it dies.
  void AddWindow(const wl_surface* surface, WaylandWindow* window);
  void RemoveWindow(const WaylandWindow* window);

  // When the held key is due to repeat. Empty while none repeats, so the event loop need not wake.
  std::optional<Clock::time_point> next_repeat() const;

  // Sends the held key again if it is due at `now`: once, however many intervals have passed.
  void Repeat(Clock::time_point now);

  // Null for a surface that is null, as for one destroyed by this client, or not a window's.
  WaylandWindow* Find(const wl_surface* surface) const;

  // Sets the cursor to the shape of `window`, if the pointer is over it.
  void UpdateCursor(const WaylandWindow* window);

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

  // A movement of the fingers on a touchpad.
  struct Swipe {
    uint32_t time = 0;  // Of the event, in milliseconds that wrap around.
    Point delta{};
  };

  // The key that repeats while it is held.
  struct Repeating {
    uint32_t code = 0;  // Of evdev.
    Clock::time_point deadline{};
  };

  // The last press of a button, which the next one may continue.
  struct Click {
    const WaylandWindow* window = nullptr;
    uint32_t button = 0;  // Of evdev.
    uint32_t time = 0;    // Of the event, in milliseconds that wrap around.
    Point position{};
    int count = 0;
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
  static void HandleAxisSource(void* data, wl_pointer* pointer, uint32_t source);
  static void HandleAxisStop(void* data, wl_pointer* pointer, uint32_t time, uint32_t axis);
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
  static void HandleRepeatInfo(void* data, wl_keyboard* keyboard, int32_t rate, int32_t delay);

  // Makes the text input once both the seat and the manager are known.
  void BindTextInput();
  void AddPointer();
  void RemovePointer();
  void AddKeyboard();
  void RemoveKeyboard();

  // Sets the cursor with the serial of the latest entry, if the compositor has cursor-shape.
  void SendCursorShape(CursorShape shape);
  // Returns which press in a row this one of `button` is.
  int CountClick(uint32_t button, uint32_t time);
  // Sends `event` to the window with the keyboard focus.
  void DeliverKey(const KeyEvent& event);
  // Queues `event` for the window under the pointer, if any.
  void Queue(PointerEvent event);
  void Scroll(uint32_t axis, float value, std::optional<float> notches);
  // Returns how fast the fingers moved up to `time`, when they left the touchpad, in logical pixels
  // per second, and forgets their movements.
  Point TakeVelocity(uint32_t time);
  // Ends an event of a wl_pointer too old to send frames.
  void FinishUnframed();
  // Delivers what the frame collected.
  void Flush();
  // Takes the keyboard focus from the window that has it.
  void Unfocus();

  Proxy<wl_seat> seat_;
  uint32_t input_serial_ = 0;
  uint32_t press_serial_ = 0;  // Of the latest key or button press; 0 before the first.
  uint32_t button_serial_ = 0;
  std::vector<const WaylandWindow*> grabs_;  // The popups that grabbed, the latest last.
  wp_cursor_shape_manager_v1* cursor_shape_manager_ = nullptr;
  zwp_text_input_manager_v3* text_input_manager_ = nullptr;
  std::vector<std::pair<const wl_surface*, WaylandWindow*>> windows_;
  WaylandTextInput text_input_{*this};

  Proxy<wl_pointer> pointer_;
  Proxy<wp_cursor_shape_device_v1> cursor_shape_;  // Of `pointer_`.
  WaylandWindow* pointer_focus_ = nullptr;
  Point position_{};           // Of the pointer in `pointer_focus_`.
  uint32_t enter_serial_ = 0;  // Of the latest wl_pointer.enter.
  std::vector<Pending> pending_;
  WaylandWindow* scroll_window_ = nullptr;  // Null while the frame has not scrolled.
  std::array<Axis, 2> axes_{};              // Indexed by wl_pointer.axis.
  uint32_t scroll_time_ = 0;                // Of the last wl_pointer.axis or axis_stop.
  bool scroll_by_finger_ = false;           // What wl_pointer.axis_source said in this frame.
  bool scroll_stopped_ = false;             // The fingers left the touchpad in this frame.
  std::vector<Swipe> swipes_;               // The latest, for the speed when they leave it.
  Click last_click_{};

  Proxy<wl_keyboard> keyboard_;
  XkbKeyboard xkb_;
  WaylandWindow* keyboard_focus_ = nullptr;
  // The evdev codes of the keys pressed since the focus came, which may be released, and what each
  // was pressed as.
  std::vector<std::pair<uint32_t, Key>> pressed_;
  std::optional<Repeating> repeating_;
  // What wl_keyboard.repeat_info says; these hold before version 4, which has no such event.
  int32_t repeat_rate_ = 25;  // Per second; 0 turns repeating off.
  std::chrono::milliseconds repeat_delay_{600};
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_WAYLAND_WAYLAND_SEAT_HPP_
