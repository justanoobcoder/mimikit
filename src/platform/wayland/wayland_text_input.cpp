#include "platform/wayland/wayland_text_input.hpp"

#include <cstdint>
#include <utility>

#include <wayland-client.h>

#include "core/text_input.hpp"
#include "platform/platform.hpp"
#include "platform/wayland/wayland_seat.hpp"
#include "platform/wayland/wayland_window.hpp"
#include "text-input-unstable-v3-client-protocol.h"

namespace mimikit {

void WaylandTextInput::Bind(zwp_text_input_manager_v3* manager, wl_seat* seat) {
  static constexpr zwp_text_input_v3_listener kListener = {
    .enter = &HandleEnter,
    .leave = &HandleLeave,
    .preedit_string = &HandlePreeditString,
    .commit_string = &HandleCommitString,
    .delete_surrounding_text = &HandleDeleteSurroundingText,
    .done = &HandleDone,
    .action = &HandleAction,
    .language = &HandleLanguage,
    .preedit_hint = &HandlePreeditHint,
  };
  text_input_.reset(zwp_text_input_manager_v3_get_text_input(manager, seat));
  if (text_input_) {
    zwp_text_input_v3_add_listener(text_input_.get(), &kListener, this);
  }
}

void WaylandTextInput::UpdateClient(const WaylandWindow* window) {
  if (window == window_) {
    state_.SetClient(window->text_input());
  }
}

void WaylandTextInput::Changed(const WaylandWindow* window, TextChangeCause cause) {
  if (window == window_) {
    state_.Changed(cause);
  }
}

void WaylandTextInput::RemoveWindow(const WaylandWindow* window) {
  if (window == window_) {
    state_.SetClient(nullptr);
    state_.Leave();
    window_ = nullptr;
  }
}

void WaylandTextInput::HandleEnter(void* data, zwp_text_input_v3* /*text_input*/,
                                   wl_surface* surface) {
  auto* self = static_cast<WaylandTextInput*>(data);
  self->window_ = self->seat_.Find(surface);
  self->state_.Enter(self->window_ != nullptr ? self->window_->text_input() : nullptr);
  self->Flush();
}

void WaylandTextInput::HandleLeave(void* data, zwp_text_input_v3* /*text_input*/,
                                   wl_surface* /*surface*/) {
  auto* self = static_cast<WaylandTextInput*>(data);
  self->state_.Leave();
  self->window_ = nullptr;
}

void WaylandTextInput::HandlePreeditString(void* data, zwp_text_input_v3* /*text_input*/,
                                           const char* text, int32_t cursor_begin,
                                           int32_t cursor_end) {
  static_cast<WaylandTextInput*>(data)->state_.PreeditString(text, cursor_begin, cursor_end);
}

void WaylandTextInput::HandleCommitString(void* data, zwp_text_input_v3* /*text_input*/,
                                          const char* text) {
  static_cast<WaylandTextInput*>(data)->state_.CommitString(text);
}

void WaylandTextInput::HandleDeleteSurroundingText(void* data, zwp_text_input_v3* /*text_input*/,
                                                   uint32_t before_length, uint32_t after_length) {
  static_cast<WaylandTextInput*>(data)->state_.DeleteSurroundingText(before_length, after_length);
}

void WaylandTextInput::HandleDone(void* data, zwp_text_input_v3* /*text_input*/, uint32_t serial) {
  auto* self = static_cast<WaylandTextInput*>(data);
  self->state_.Done(serial);
  self->Flush();
}

void WaylandTextInput::Enable() { zwp_text_input_v3_enable(text_input_.get()); }

void WaylandTextInput::Disable() { zwp_text_input_v3_disable(text_input_.get()); }

void WaylandTextInput::SetSurroundingText(const SurroundingText& surrounding) {
  zwp_text_input_v3_set_surrounding_text(text_input_.get(), surrounding.text.c_str(),
                                         static_cast<int32_t>(surrounding.cursor),
                                         static_cast<int32_t>(surrounding.anchor));
}

void WaylandTextInput::SetChangeCause(TextChangeCause cause) {
  zwp_text_input_v3_set_text_change_cause(text_input_.get(),
                                          cause == TextChangeCause::kInputMethod
                                            ? ZWP_TEXT_INPUT_V3_CHANGE_CAUSE_INPUT_METHOD
                                            : ZWP_TEXT_INPUT_V3_CHANGE_CAUSE_OTHER);
}

void WaylandTextInput::SetContentType(bool password) {
  uint32_t hint = ZWP_TEXT_INPUT_V3_CONTENT_HINT_NONE;
  if (password) {
    hint |= ZWP_TEXT_INPUT_V3_CONTENT_HINT_HIDDEN_TEXT |
            ZWP_TEXT_INPUT_V3_CONTENT_HINT_SENSITIVE_DATA;
  }
  if (zwp_text_input_v3_get_version(text_input_.get()) >=
      ZWP_TEXT_INPUT_V3_CONTENT_HINT_PREEDIT_SHOWN_SINCE_VERSION) {
    hint |= ZWP_TEXT_INPUT_V3_CONTENT_HINT_PREEDIT_SHOWN;
  }
  zwp_text_input_v3_set_content_type(text_input_.get(), hint,
                                     password ? ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_PASSWORD
                                              : ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NORMAL);
}

void WaylandTextInput::SetCursorRectangle(const Rect& rect) {
  // The window's geometry is its whole surface, so window coordinates are those of the surface.
  zwp_text_input_v3_set_cursor_rectangle(
    text_input_.get(), static_cast<int32_t>(rect.x), static_cast<int32_t>(rect.y),
    static_cast<int32_t>(rect.width), static_cast<int32_t>(rect.height));
}

void WaylandTextInput::Commit() { zwp_text_input_v3_commit(text_input_.get()); }

void WaylandTextInput::Edit(const TextInputEdit& edit) {
  if (WindowDelegate* delegate = window_->input_delegate()) {
    delegate->OnTextInput(edit);
  }
}

void WaylandTextInput::EndComposition() {
  if (WindowDelegate* delegate = window_->input_delegate()) {
    delegate->OnTextInputLost();
  }
}

}  // namespace mimikit
