#include "platform/wayland/wayland_seat.hpp"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cstdint>
#include <optional>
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

namespace mimikit {
namespace {

// The newest wl_seat whose events the listeners below handle.
constexpr uint32_t kSeatVersion = 8;

// How far one notch of a wheel scrolls, in logical pixels: three lines of text.
constexpr float kPixelsPerNotch = 48;

// What wl_pointer.axis_value120 calls one notch.
constexpr float kValuePerNotch = 120;

Point ToPoint(wl_fixed_t x, wl_fixed_t y) {
  return {static_cast<float>(wl_fixed_to_double(x)), static_cast<float>(wl_fixed_to_double(y))};
}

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

}  // namespace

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
}

void WaylandSeat::AddWindow(const wl_surface* surface, WaylandWindow* window) {
  windows_.emplace_back(surface, window);
}

void WaylandSeat::RemoveWindow(const WaylandWindow* window) {
  std::erase_if(windows_, [window](const auto& entry) { return entry.second == window; });
  std::erase_if(pending_, [window](const Pending& pending) { return pending.window == window; });
  for (WaylandWindow** held : {&pointer_focus_, &scroll_window_, &keyboard_focus_}) {
    if (*held == window) {
      *held = nullptr;
    }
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

void WaylandSeat::Queue(PointerEvent event) {
  if (pointer_focus_ != nullptr) {
    event.position = position_;
    pending_.push_back({.window = pointer_focus_, .event = event});
  }
}

void WaylandSeat::Flush() {
  // A delegate cannot destroy a window or dispatch events, so `pending_` stays as it is.
  for (const Pending& pending : pending_) {
    if (WindowDelegate* delegate = pending.window->input_delegate()) {
      delegate->OnPointer(pending.event);
    }
  }
  pending_.clear();

  WaylandWindow* window = std::exchange(scroll_window_, nullptr);
  if (window == nullptr) {
    return;
  }
  const auto delta = [](const Axis& axis) {
    return axis.notches ? *axis.notches * kPixelsPerNotch : axis.value;
  };
  const ScrollEvent event = {
    .position = position_,
    .delta = {delta(axes_[WL_POINTER_AXIS_HORIZONTAL_SCROLL]),
              delta(axes_[WL_POINTER_AXIS_VERTICAL_SCROLL])},
  };
  axes_ = {};
  if (WindowDelegate* delegate = window->input_delegate()) {
    delegate->OnScroll(event);
  }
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

void WaylandSeat::HandlePointerEnter(void* data, wl_pointer* pointer, uint32_t serial,
                                     wl_surface* surface, wl_fixed_t x, wl_fixed_t y) {
  auto* self = static_cast<WaylandSeat*>(data);
  // The cursor is undefined on every entry until it is set with that entry's serial.
  if (self->cursor_shape_manager_ != nullptr) {
    if (!self->cursor_shape_) {
      self->cursor_shape_.reset(
        wp_cursor_shape_manager_v1_get_pointer(self->cursor_shape_manager_, pointer));
    }
    if (self->cursor_shape_) {
      wp_cursor_shape_device_v1_set_shape(self->cursor_shape_.get(), serial,
                                          WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
    }
  }
  self->pointer_focus_ = self->Find(surface);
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

void WaylandSeat::HandleButton(void* data, wl_pointer* /*pointer*/, uint32_t /*serial*/,
                               uint32_t /*time*/, uint32_t button, uint32_t state) {
  auto* self = static_cast<WaylandSeat*>(data);
  self->Queue({.action = state == WL_POINTER_BUTTON_STATE_PRESSED ? PointerAction::kPress
                                                                  : PointerAction::kRelease,
               .button = ToButton(button)});
  self->FinishUnframed();
}

void WaylandSeat::HandleAxis(void* data, wl_pointer* /*pointer*/, uint32_t /*time*/, uint32_t axis,
                             wl_fixed_t value) {
  auto* self = static_cast<WaylandSeat*>(data);
  self->Scroll(axis, static_cast<float>(wl_fixed_to_double(value)), std::nullopt);
  self->FinishUnframed();
}

void WaylandSeat::HandleFrame(void* data, wl_pointer* /*pointer*/) {
  static_cast<WaylandSeat*>(data)->Flush();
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
  static_cast<WaylandSeat*>(data)->xkb_.SetKeymap(format, fd, size);
}

// The keys already held are not presses, so `keys` is not read.
void WaylandSeat::HandleKeyboardEnter(void* data, wl_keyboard* /*keyboard*/, uint32_t /*serial*/,
                                      wl_surface* surface, wl_array* /*keys*/) {
  auto* self = static_cast<WaylandSeat*>(data);
  self->keyboard_focus_ = self->Find(surface);
  self->pressed_.clear();
  if (self->keyboard_focus_ != nullptr) {
    if (WindowDelegate* delegate = self->keyboard_focus_->input_delegate()) {
      delegate->OnFocusChange(true);
    }
  }
}

void WaylandSeat::HandleKeyboardLeave(void* data, wl_keyboard* /*keyboard*/, uint32_t /*serial*/,
                                      wl_surface* /*surface*/) {
  static_cast<WaylandSeat*>(data)->Unfocus();
}

void WaylandSeat::Unfocus() {
  if (WaylandWindow* window = std::exchange(keyboard_focus_, nullptr)) {
    if (WindowDelegate* delegate = window->input_delegate()) {
      delegate->OnFocusChange(false);
    }
  }
}

void WaylandSeat::HandleKey(void* data, wl_keyboard* /*keyboard*/, uint32_t /*serial*/,
                            uint32_t /*time*/, uint32_t key, uint32_t state) {
  auto* self = static_cast<WaylandSeat*>(data);
  if (self->keyboard_focus_ == nullptr) {
    return;
  }
  const bool pressed = state == WL_KEYBOARD_KEY_STATE_PRESSED;
  std::optional<KeyEvent> event = self->xkb_.Translate(key, pressed);
  if (pressed) {
    if (event) {
      self->pressed_.emplace_back(key, event->key);
    }
  } else {
    const auto held = std::ranges::find(self->pressed_, key, &std::pair<uint32_t, Key>::first);
    if (held == self->pressed_.end()) {
      return;  // Held since before the focus came.
    }
    // What the key would be now may differ, if a modifier changed while it was down.
    if (event) {
      event->key = held->second;
    }
    self->pressed_.erase(held);
  }
  WindowDelegate* delegate = self->keyboard_focus_->input_delegate();
  if (event && delegate != nullptr) {
    delegate->OnKey(*event);
  }
}

void WaylandSeat::HandleModifiers(void* data, wl_keyboard* /*keyboard*/, uint32_t /*serial*/,
                                  uint32_t depressed, uint32_t latched, uint32_t locked,
                                  uint32_t group) {
  static_cast<WaylandSeat*>(data)->xkb_.UpdateModifiers(depressed, latched, locked, group);
}

}  // namespace mimikit
