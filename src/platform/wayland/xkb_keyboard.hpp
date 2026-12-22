#ifndef MIMIKIT_PLATFORM_WAYLAND_XKB_KEYBOARD_HPP_
#define MIMIKIT_PLATFORM_WAYLAND_XKB_KEYBOARD_HPP_

#include <cstdint>
#include <memory>
#include <optional>

#include <xkbcommon/xkbcommon.h>

#include "core/input.hpp"

namespace mimikit {

struct XkbDeleter {
  void operator()(xkb_context* object) const { xkb_context_unref(object); }
  void operator()(xkb_keymap* object) const { xkb_keymap_unref(object); }
  void operator()(xkb_state* object) const { xkb_state_unref(object); }
};

// The keyboard layout and modifier state of one wl_keyboard, which turn key codes into `Key`s.
class XkbKeyboard {
 public:
  // Replaces the keymap with the one of a wl_keyboard.keymap event, and closes `fd`. Without a
  // keymap that compiles, no key translates.
  void SetKeymap(uint32_t format, int fd, uint32_t size);

  // Takes a wl_keyboard.modifiers event.
  void UpdateModifiers(uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group);

  // Translates the evdev key `code`, with the modifiers in effect. Empty without a keymap. With a
  // command modifier, a key of a non-Latin layout is the shortcut letter that another layout of the
  // keymap has on it.
  std::optional<KeyEvent> Translate(uint32_t code, bool pressed) const;

  // Whether holding the evdev key `code` repeats it. False without a keymap.
  bool Repeats(uint32_t code) const;

  // The modifiers in effect, including those a layout consumes to pick a symbol. None without a
  // keymap.
  KeyModifiers modifiers() const;

 private:
  std::unique_ptr<xkb_context, XkbDeleter> context_;
  std::unique_ptr<xkb_keymap, XkbDeleter> keymap_;
  std::unique_ptr<xkb_state, XkbDeleter> state_;  // Set whenever `keymap_` is.
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_WAYLAND_XKB_KEYBOARD_HPP_
