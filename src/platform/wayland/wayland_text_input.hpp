#ifndef MIMIKIT_PLATFORM_WAYLAND_WAYLAND_TEXT_INPUT_HPP_
#define MIMIKIT_PLATFORM_WAYLAND_WAYLAND_TEXT_INPUT_HPP_

#include <cstdint>

#include <wayland-client.h>

#include "core/text_input.hpp"
#include "mimikit/geometry.hpp"
#include "platform/wayland/proxy.hpp"
#include "platform/wayland/text_input_state.hpp"

namespace mimikit {

class WaylandSeat;
class WaylandWindow;

// The zwp_text_input_v3 of a seat, which all windows share: carries the requests and events of a
// TextInputState. Belongs to the UI thread.
class WaylandTextInput final : private TextInputPeer {
 public:
  // `seat` must outlive the object.
  explicit WaylandTextInput(const WaylandSeat& seat) : seat_(seat) {}

  // Makes the protocol object. Until then, nothing is sent.
  void Bind(zwp_text_input_manager_v3* manager, wl_seat* seat);
  // Drops the protocol object, as its seat is gone. A composition stays as text.
  void Unbind();

  // `window` has another text field focused.
  void UpdateClient(const WaylandWindow* window);
  // The text, selection or cursor of the text field of `window` may have changed.
  void Changed(const WaylandWindow* window, TextChangeCause cause);
  // Tells the input method what changed. To be called after every event and task.
  void Flush() { state_.Flush(); }
  // `window` is about to be destroyed.
  void RemoveWindow(const WaylandWindow* window);

 private:
  static void HandleEnter(void* data, zwp_text_input_v3* text_input, wl_surface* surface);
  static void HandleLeave(void* data, zwp_text_input_v3* text_input, wl_surface* surface);
  static void HandlePreeditString(void* data, zwp_text_input_v3* text_input, const char* text,
                                  int32_t cursor_begin, int32_t cursor_end);
  static void HandleCommitString(void* data, zwp_text_input_v3* text_input, const char* text);
  static void HandleDeleteSurroundingText(void* data, zwp_text_input_v3* text_input,
                                          uint32_t before_length, uint32_t after_length);
  static void HandleDone(void* data, zwp_text_input_v3* text_input, uint32_t serial);
  // Version 2. No action is ever offered, and the other two only refine how a preedit looks.
  static void HandleAction(void* /*data*/, zwp_text_input_v3* /*text_input*/, uint32_t /*action*/,
                           uint32_t /*serial*/) {}
  static void HandleLanguage(void* /*data*/, zwp_text_input_v3* /*text_input*/,
                             const char* /*language*/) {}
  static void HandlePreeditHint(void* /*data*/, zwp_text_input_v3* /*text_input*/,
                                uint32_t /*start*/, uint32_t /*end*/, uint32_t /*hint*/) {}

  void Enable() override;
  void Disable() override;
  void SetSurroundingText(const SurroundingText& surrounding) override;
  void SetOtherCause() override;
  void SetContentType(bool password, bool multiline) override;
  void SetCursorRectangle(const Rect& rect) override;
  void Commit() override;
  void Edit(const TextInputEdit& edit) override;
  void EndComposition() override;

  const WaylandSeat& seat_;
  Proxy<zwp_text_input_v3> text_input_;
  WaylandWindow* window_ = nullptr;  // The one that has the text-input focus.
  TextInputState state_{*this};
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_WAYLAND_WAYLAND_TEXT_INPUT_HPP_
