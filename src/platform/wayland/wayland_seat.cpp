#include "platform/wayland/wayland_seat.hpp"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <wayland-client.h>

#include "core/input.hpp"
#include "cursor-shape-v1-client-protocol.h"
#include "mimikit/geometry.hpp"
#include "platform/platform.hpp"
#include "platform/wayland/proxy.hpp"
#include "platform/wayland/wayland_window.hpp"
#include "platform/wayland/xkb_keyboard.hpp"
#include "xdg-shell-client-protocol.h"

namespace mimikit {
namespace {

// The newest wl_seat whose events the listeners below handle.
constexpr uint32_t kSeatVersion = 8;

// How far one notch of a wheel scrolls, in logical pixels: three lines of text.
constexpr float kPixelsPerNotch = 48;
// The time over which the speed of the fingers is taken, long enough to even out single events.
constexpr uint32_t kSwipeMilliseconds = 100;
// Fingers that have not moved for this long when they leave the touchpad were resting on it.
constexpr uint32_t kRestMilliseconds = 50;

// What wl_pointer.axis_value120 calls one notch.
constexpr float kValuePerNotch = 120;

// How long after a press, and how far from it in logical pixels, the next one continues it.
constexpr uint32_t kClickMilliseconds = 400;
constexpr float kClickDistance = 4;

PointerButton ToButton(uint32_t button) {
  switch (button) {
    case BTN_LEFT:
      return PointerButton::kPrimary;
    case BTN_RIGHT:
      return PointerButton::kSecondary;
    case BTN_MIDDLE:
      return PointerButton::kMiddle;
    default:
      return PointerButton::kOther;
  }
}

uint32_t ToShape(CursorShape shape) {
  switch (shape) {
    case CursorShape::kDefault:
      return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT;
    case CursorShape::kText:
      return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT;
    case CursorShape::kPointer:
      return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER;
    case CursorShape::kGrab:
      return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_GRAB;
    case CursorShape::kGrabbing:
      return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_GRABBING;
    case CursorShape::kResizeHorizontal:
      return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_EW_RESIZE;
    case CursorShape::kResizeVertical:
      return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NS_RESIZE;
    case CursorShape::kResizeDiagonalDown:
      return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NWSE_RESIZE;
    case CursorShape::kResizeDiagonalUp:
      return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NESW_RESIZE;
    case CursorShape::kHidden:
      break;  // Not one of the protocol: see SendCursorShape.
  }
  return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT;
}

}  // namespace

Point ToPoint(wl_fixed_t x, wl_fixed_t y) {
  return {static_cast<float>(wl_fixed_to_double(x)), static_cast<float>(wl_fixed_to_double(y))};
}

void WaylandSeat::Bind(wl_registry* registry, uint32_t name, uint32_t version) {
  static constexpr wl_seat_listener kListener = {.capabilities = &HandleCapabilities,
                                                 .name = &HandleName};
  if (seat_) {
    return;
  }
  seat_.reset(static_cast<wl_seat*>(
    wl_registry_bind(registry, name, &wl_seat_interface, std::min(version, kSeatVersion))));
  if (seat_) {
    wl_seat_add_listener(seat_.get(), &kListener, this);
  }
  BindTextInput();
}

void WaylandSeat::Unbind() {
  // First, so that nothing done in response grabs or moves with a seat that is gone.
  input_serial_ = 0;
  press_serial_ = 0;
  button_serial_ = 0;
  grabs_.clear();
  last_click_ = {};
  // While its field still has the focus.
  text_input_.Unbind();
  if (pointer_) {
    RemovePointer();
  }
  if (keyboard_) {
    RemoveKeyboard();
  }
  seat_.reset();
}

void WaylandSeat::set_text_input_manager(zwp_text_input_manager_v3* manager) {
  text_input_manager_ = manager;
  BindTextInput();
}

void WaylandSeat::BindTextInput() {
  if (seat_ && text_input_manager_ != nullptr) {
    text_input_.Bind(text_input_manager_, seat_.get());
  }
}

void WaylandSeat::GrabPopup(xdg_popup* popup, const WaylandWindow* window,
                            const WaylandWindow* parent) {
  const bool topmost = grabs_.empty() ? !parent->is_popup() : grabs_.back() == parent;
  if (!seat_ || press_serial_ == 0 || !topmost) {
    return;
  }
  xdg_popup_grab(popup, seat_.get(), press_serial_);
  grabs_.push_back(window);
}

void WaylandSeat::EndGrab(const WaylandWindow* window) { std::erase(grabs_, window); }

void WaylandSeat::AddWindow(const wl_surface* surface, WaylandWindow* window) {
  windows_.emplace_back(surface, window);
}

void WaylandSeat::RemoveWindow(const WaylandWindow* window) {
  EndGrab(window);
  std::erase_if(windows_, [window](const auto& entry) { return entry.second == window; });
  std::erase_if(pending_, [window](const Pending& pending) { return pending.window == window; });
  for (WaylandWindow** held : {&pointer_focus_, &scroll_window_, &keyboard_focus_}) {
    if (*held == window) {
      *held = nullptr;
    }
  }
  // Whichever window it was: a click that closed a popup is not the first half of a double click.
  last_click_ = {};
  text_input_.RemoveWindow(window);
}

void WaylandSeat::UpdateCursor(const WaylandWindow* window) {
  if (window == pointer_focus_) {
    SendCursorShape(window->cursor());
  }
}

void WaylandSeat::SendCursorShape(CursorShape shape) {
  if (cursor_shape_manager_ == nullptr) {
    return;
  }
  if (!cursor_shape_) {
    cursor_shape_.reset(
      wp_cursor_shape_manager_v1_get_pointer(cursor_shape_manager_, pointer_.get()));
  }
  // Not hidden without the protocol either, as nothing could bring the pointer back.
  if (!cursor_shape_) {
    return;
  }
  if (shape == CursorShape::kHidden) {
    wl_pointer_set_cursor(pointer_.get(), enter_serial_, nullptr, 0, 0);
  } else {
    wp_cursor_shape_device_v1_set_shape(cursor_shape_.get(), enter_serial_, ToShape(shape));
  }
}

WaylandWindow* WaylandSeat::Find(const wl_surface* surface) const {
  const auto found =
    std::ranges::find(windows_, surface, [](const auto& entry) { return entry.first; });
  return found != windows_.end() ? found->second : nullptr;
}

void WaylandSeat::HandleCapabilities(void* data, wl_seat* /*seat*/, uint32_t capabilities) {
  auto* self = static_cast<WaylandSeat*>(data);
  const bool pointer = (capabilities & WL_SEAT_CAPABILITY_POINTER) != 0;
  if (pointer && !self->pointer_) {
    self->AddPointer();
  } else if (!pointer && self->pointer_) {
    self->RemovePointer();
  }
  const bool keyboard = (capabilities & WL_SEAT_CAPABILITY_KEYBOARD) != 0;
  if (keyboard && !self->keyboard_) {
    self->AddKeyboard();
  } else if (!keyboard && self->keyboard_) {
    self->RemoveKeyboard();
  }
}

void WaylandSeat::AddPointer() {
  // axis_relative_direction is newer than `kSeatVersion`.
  static constexpr wl_pointer_listener kListener = {
    .enter = &HandlePointerEnter,
    .leave = &HandlePointerLeave,
    .motion = &HandleMotion,
    .button = &HandleButton,
    .axis = &HandleAxis,
    .frame = &HandleFrame,
    .axis_source = &HandleAxisSource,
    .axis_stop = &HandleAxisStop,
    .axis_discrete = &HandleAxisDiscrete,
    .axis_value120 = &HandleAxisValue120,
  };
  pointer_.reset(wl_seat_get_pointer(seat_.get()));
  if (pointer_) {
    wl_pointer_add_listener(pointer_.get(), &kListener, this);
  }
}

void WaylandSeat::RemovePointer() {
  Queue({.action = PointerAction::kLeave});
  Flush();
  pointer_focus_ = nullptr;
  cursor_shape_.reset();
  pointer_.reset();
}

void WaylandSeat::AddKeyboard() {
  static constexpr wl_keyboard_listener kListener = {
    .keymap = &HandleKeymap,
    .enter = &HandleKeyboardEnter,
    .leave = &HandleKeyboardLeave,
    .key = &HandleKey,
    .modifiers = &HandleModifiers,
    .repeat_info = &HandleRepeatInfo,
  };
  keyboard_.reset(wl_seat_get_keyboard(seat_.get()));
  if (keyboard_) {
    wl_keyboard_add_listener(keyboard_.get(), &kListener, this);
  }
}

void WaylandSeat::RemoveKeyboard() {
  Unfocus();
  keyboard_.reset();
  xkb_ = {};
}

int WaylandSeat::CountClick(uint32_t button, uint32_t time) {
  const float dx = position_.x - last_click_.position.x;
  const float dy = position_.y - last_click_.position.y;
  // The subtraction of the times is right across their wrap.
  const bool continues = last_click_.window == pointer_focus_ && last_click_.button == button &&
                         time - last_click_.time <= kClickMilliseconds &&
                         (dx * dx) + (dy * dy) <= kClickDistance * kClickDistance;
  last_click_ = {.window = pointer_focus_,
                 .button = button,
                 .time = time,
                 .position = position_,
                 .count = continues ? last_click_.count + 1 : 1};
  return last_click_.count;
}

void WaylandSeat::Queue(PointerEvent event) {
  if (pointer_focus_ != nullptr) {
    event.position = position_;
    // Without the focus no wl_keyboard.modifiers arrives, so what is known may be long released.
    if (keyboard_focus_ != nullptr) {
      event.modifiers = xkb_.modifiers();
    }
    pending_.push_back({.window = pointer_focus_, .event = event});
  }
}

void WaylandSeat::Flush() {
  // A delegate cannot destroy a window or dispatch events, so `pending_` stays as it is.
  for (const Pending& pending : pending_) {
    if (WindowDelegate* delegate = pending.window->input_delegate()) {
      delegate->OnPointer(pending.event);
    }
    text_input_.Flush();
  }
  pending_.clear();

  WaylandWindow* window = std::exchange(scroll_window_, nullptr);
  const bool by_finger = std::exchange(scroll_by_finger_, false);
  const bool stopped = std::exchange(scroll_stopped_, false);
  // Also without a window: one destroyed since its events came leaves them behind.
  const std::array<Axis, 2> axes = std::exchange(axes_, {});
  if (window == nullptr) {
    return;
  }
  const auto delta = [](const Axis& axis) {
    return axis.notches ? *axis.notches * kPixelsPerNotch : axis.value;
  };
  ScrollEvent event = {
    .position = position_,
    .delta = {delta(axes[WL_POINTER_AXIS_HORIZONTAL_SCROLL]),
              delta(axes[WL_POINTER_AXIS_VERTICAL_SCROLL])},
    .wheel = std::ranges::any_of(axes, [](const Axis& axis) { return axis.notches.has_value(); }),
    .fingers = by_finger,
  };
  // As other toolkits do on Wayland, where the compositor leaves it to the client. Modifiers are
  // only known with the keyboard focus.
  if (event.wheel && event.delta.x == 0 && keyboard_focus_ != nullptr && xkb_.modifiers().shift) {
    std::swap(event.delta.x, event.delta.y);
  }
  if (event.wheel) {
    swipes_.clear();
  } else if (by_finger && event.delta != Point{}) {
    std::erase_if(swipes_, [this](const Swipe& swipe) {
      return scroll_time_ - swipe.time > kSwipeMilliseconds;
    });
    swipes_.push_back({.time = scroll_time_, .delta = event.delta});
  }
  if (stopped) {
    // Not for the stop of the second axis.
    event.lifted = !swipes_.empty();
    event.velocity = TakeVelocity(scroll_time_);
    if (event.delta == Point{} && !event.lifted) {
      return;
    }
  }
  if (WindowDelegate* delegate = window->input_delegate()) {
    delegate->OnScroll(event);
  }
  text_input_.Flush();
}

Point WaylandSeat::TakeVelocity(uint32_t time) {
  const std::vector<Swipe> swipes = std::exchange(swipes_, {});
  // The subtractions of the times are right across their wrap.
  if (swipes.empty() || time - swipes.back().time > kRestMilliseconds) {
    return {};
  }
  const auto first = std::ranges::find_if(
    swipes, [time](const Swipe& swipe) { return time - swipe.time <= kSwipeMilliseconds; });
  const uint32_t passed = swipes.back().time - first->time;
  if (passed == 0) {
    return {};
  }
  // The first one only starts the clock: its movement was before that.
  Point way;
  for (const Swipe& swipe : std::span(first + 1, swipes.end())) {
    way.x += swipe.delta.x;
    way.y += swipe.delta.y;
  }
  const float seconds = static_cast<float>(passed) / 1000;
  return {.x = way.x / seconds, .y = way.y / seconds};
}

void WaylandSeat::FinishUnframed() {
  if (wl_pointer_get_version(pointer_.get()) < WL_POINTER_FRAME_SINCE_VERSION) {
    Flush();
  }
}

void WaylandSeat::Scroll(uint32_t axis, float value, std::optional<float> notches) {
  if (pointer_focus_ == nullptr || axis >= axes_.size()) {
    return;
  }
  scroll_window_ = pointer_focus_;
  axes_[axis].value += value;
  if (notches) {
    axes_[axis].notches = axes_[axis].notches.value_or(0) + *notches;
  }
}

void WaylandSeat::HandlePointerEnter(void* data, wl_pointer* /*pointer*/, uint32_t serial,
                                     wl_surface* surface, wl_fixed_t x, wl_fixed_t y) {
  auto* self = static_cast<WaylandSeat*>(data);
  self->pointer_focus_ = self->Find(surface);
  self->swipes_.clear();
  // The cursor is undefined on every entry until it is set with that entry's serial.
  self->enter_serial_ = serial;
  self->SendCursorShape(self->pointer_focus_ != nullptr ? self->pointer_focus_->cursor()
                                                        : CursorShape::kDefault);
  self->position_ = ToPoint(x, y);
  self->Queue({.action = PointerAction::kMove});
  self->FinishUnframed();
}

void WaylandSeat::HandlePointerLeave(void* data, wl_pointer* /*pointer*/, uint32_t /*serial*/,
                                     wl_surface* /*surface*/) {
  auto* self = static_cast<WaylandSeat*>(data);
  self->Queue({.action = PointerAction::kLeave});
  self->pointer_focus_ = nullptr;
  self->FinishUnframed();
}

void WaylandSeat::HandleMotion(void* data, wl_pointer* /*pointer*/, uint32_t /*time*/, wl_fixed_t x,
                               wl_fixed_t y) {
  auto* self = static_cast<WaylandSeat*>(data);
  self->position_ = ToPoint(x, y);
  self->Queue({.action = PointerAction::kMove});
  self->FinishUnframed();
}

void WaylandSeat::HandleButton(void* data, wl_pointer* /*pointer*/, uint32_t serial, uint32_t time,
                               uint32_t button, uint32_t state) {
  auto* self = static_cast<WaylandSeat*>(data);
  const bool pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;
  if (pressed) {
    self->input_serial_ = serial;
    self->press_serial_ = serial;
    self->button_serial_ = serial;
  }
  self->Queue({.action = pressed ? PointerAction::kPress : PointerAction::kRelease,
               .button = ToButton(button),
               .clicks = pressed ? self->CountClick(button, time) : 0});
  self->FinishUnframed();
}

void WaylandSeat::HandleAxis(void* data, wl_pointer* /*pointer*/, uint32_t time, uint32_t axis,
                             wl_fixed_t value) {
  auto* self = static_cast<WaylandSeat*>(data);
  self->scroll_time_ = time;
  self->Scroll(axis, static_cast<float>(wl_fixed_to_double(value)), std::nullopt);
  self->FinishUnframed();
}

void WaylandSeat::HandleFrame(void* data, wl_pointer* /*pointer*/) {
  static_cast<WaylandSeat*>(data)->Flush();
}

// This and axis_stop are sent from version 5, and only with frames.
void WaylandSeat::HandleAxisSource(void* data, wl_pointer* /*pointer*/, uint32_t source) {
  static_cast<WaylandSeat*>(data)->scroll_by_finger_ = source == WL_POINTER_AXIS_SOURCE_FINGER;
}

// Comes for each axis, maybe in frames of their own. The first one speaks for both, so that they
// can be compared.
void WaylandSeat::HandleAxisStop(void* data, wl_pointer* /*pointer*/, uint32_t time,
                                 uint32_t axis) {
  auto* self = static_cast<WaylandSeat*>(data);
  self->Scroll(axis, 0, std::nullopt);
  self->scroll_time_ = time;
  self->scroll_stopped_ = true;
}

// Sent from version 5 to 7, and only with frames.
void WaylandSeat::HandleAxisDiscrete(void* data, wl_pointer* /*pointer*/, uint32_t axis,
                                     int32_t discrete) {
  static_cast<WaylandSeat*>(data)->Scroll(axis, 0, static_cast<float>(discrete));
}

// Sent from version 8 instead of axis_discrete.
void WaylandSeat::HandleAxisValue120(void* data, wl_pointer* /*pointer*/, uint32_t axis,
                                     int32_t value) {
  static_cast<WaylandSeat*>(data)->Scroll(axis, 0, static_cast<float>(value) / kValuePerNotch);
}

void WaylandSeat::HandleKeymap(void* data, wl_keyboard* /*keyboard*/, uint32_t format, int32_t fd,
                               uint32_t size) {
  auto* self = static_cast<WaylandSeat*>(data);
  self->repeating_.reset();
  self->xkb_.SetKeymap(format, fd, size);
}

// The keys already held are not presses, so `keys` is not read.
void WaylandSeat::HandleKeyboardEnter(void* data, wl_keyboard* /*keyboard*/, uint32_t serial,
                                      wl_surface* surface, wl_array* /*keys*/) {
  auto* self = static_cast<WaylandSeat*>(data);
  self->input_serial_ = serial;
  self->keyboard_focus_ = self->Find(surface);
  self->xkb_.ResetCompose();
  self->pressed_.clear();
  self->repeating_.reset();
  if (self->keyboard_focus_ != nullptr) {
    if (WindowDelegate* delegate = self->keyboard_focus_->input_delegate()) {
      delegate->OnFocusChange(true);
    }
  }
  self->text_input_.Flush();
}

void WaylandSeat::HandleKeyboardLeave(void* data, wl_keyboard* /*keyboard*/, uint32_t /*serial*/,
                                      wl_surface* /*surface*/) {
  static_cast<WaylandSeat*>(data)->Unfocus();
}

void WaylandSeat::Unfocus() {
  repeating_.reset();
  if (WaylandWindow* window = std::exchange(keyboard_focus_, nullptr)) {
    if (WindowDelegate* delegate = window->input_delegate()) {
      delegate->OnFocusChange(false);
    }
  }
  text_input_.Flush();
}

void WaylandSeat::HandleKey(void* data, wl_keyboard* /*keyboard*/, uint32_t serial,
                            uint32_t /*time*/, uint32_t key, uint32_t state) {
  auto* self = static_cast<WaylandSeat*>(data);
  if (self->keyboard_focus_ == nullptr) {
    return;
  }
  const bool pressed = state == WL_KEYBOARD_KEY_STATE_PRESSED;
  if (pressed) {
    self->input_serial_ = serial;
    self->press_serial_ = serial;
  }
  std::optional<KeyEvent> event = self->xkb_.Translate(key, pressed);
  const auto held = std::ranges::find(self->pressed_, key, &std::pair<uint32_t, Key>::first);
  if (pressed) {
    if (!event) {
      return;
    }
    // An input method forwards a held key as one press after another.
    event->repeated = held != self->pressed_.end();
    self->xkb_.Compose(key, *event);
    if (event->repeated) {
      held->second = event->key;
    } else {
      self->pressed_.emplace_back(key, event->key);
    }
    // A key that does not repeat, as a modifier, leaves the repetition running.
    if (self->repeat_rate_ > 0 && self->xkb_.Repeats(key)) {
      self->repeating_ = {.code = key, .deadline = Clock::now() + self->repeat_delay_};
    }
  } else {
    if (held == self->pressed_.end()) {
      return;  // Held since before the focus came.
    }
    // What the key would be now may differ, if a modifier changed while it was down.
    if (event) {
      event->key = held->second;
    }
    self->pressed_.erase(held);
    if (self->repeating_ && self->repeating_->code == key) {
      self->repeating_.reset();
    }
  }
  if (event) {
    self->DeliverKey(*event);
  }
}

void WaylandSeat::DeliverKey(const KeyEvent& event) {
  if (WindowDelegate* delegate = keyboard_focus_->input_delegate()) {
    delegate->OnKey(event);
  }
  text_input_.Flush();
}

std::optional<WaylandSeat::Clock::time_point> WaylandSeat::next_repeat() const {
  if (!repeating_ || keyboard_focus_ == nullptr || keyboard_focus_->input_delegate() == nullptr) {
    return std::nullopt;
  }
  return repeating_->deadline;
}

void WaylandSeat::Repeat(Clock::time_point now) {
  const std::optional<Clock::time_point> due = next_repeat();
  if (!due || now < *due) {
    return;
  }
  // From now, not from the deadline: after a stall the missed repeats are dropped.
  repeating_->deadline = now + (Clock::duration(std::chrono::seconds(1)) / repeat_rate_);
  std::optional<KeyEvent> event = xkb_.Translate(repeating_->code, true);
  const auto held = std::ranges::find(pressed_, repeating_->code, &std::pair<uint32_t, Key>::first);
  if (event && held != pressed_.end()) {
    event->repeated = true;
    xkb_.Compose(repeating_->code, *event);
    event->key = held->second;
    DeliverKey(*event);
  }
}

void WaylandSeat::HandleRepeatInfo(void* data, wl_keyboard* /*keyboard*/, int32_t rate,
                                   int32_t delay) {
  auto* self = static_cast<WaylandSeat*>(data);
  self->repeat_rate_ = rate;
  self->repeat_delay_ = std::chrono::milliseconds(delay);
  if (rate <= 0) {
    self->repeating_.reset();
  }
}

void WaylandSeat::HandleModifiers(void* data, wl_keyboard* /*keyboard*/, uint32_t /*serial*/,
                                  uint32_t depressed, uint32_t latched, uint32_t locked,
                                  uint32_t group) {
  static_cast<WaylandSeat*>(data)->xkb_.UpdateModifiers(depressed, latched, locked, group);
}

}  // namespace mimikit
