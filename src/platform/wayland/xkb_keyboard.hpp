#ifndef MIMIKIT_PLATFORM_WAYLAND_XKB_KEYBOARD_HPP_
#define MIMIKIT_PLATFORM_WAYLAND_XKB_KEYBOARD_HPP_

#include <cstdint>
#include <memory>
#include <optional>

#include <xkbcommon/xkbcommon-compose.h>
#include <xkbcommon/xkbcommon.h>

#include "core/input.hpp"

namespace mimikit {

struct XkbDeleter {
  void operator()(xkb_context* object) const { xkb_context_unref(object); }
  void operator()(xkb_keymap* object) const { xkb_keymap_unref(object); }
  void operator()(xkb_state* object) const { xkb_state_unref(object); }
  void operator()(xkb_compose_table* object) const { xkb_compose_table_unref(object); }
  void operator()(xkb_compose_state* object) const { xkb_compose_state_unref(object); }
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

  // Puts the keys of a sequence together, such as a dead acute and `e`, for an app without an input
  // method that does so. `event` is what Translate made of the press of `code`, and becomes what
  // the sequence types, or a key that types nothing while more is to come. A key that does not go
  // on with the sequence ends it and counts for itself.
  void Compose(uint32_t code, KeyEvent& event);
  // Forgets the keys of a sequence that has not ended.
  void ResetCompose();

  // Whether holding the evdev key `code` repeats it. False without a keymap.
  bool Repeats(uint32_t code) const;

  // The modifiers in effect, including those a layout consumes to pick a symbol. None without a
  // keymap.
  KeyModifiers modifiers() const;

 private:
  // Reads the sequences of the locale, once.
  void LoadCompose();

  std::unique_ptr<xkb_context, XkbDeleter> context_;
  std::unique_ptr<xkb_keymap, XkbDeleter> keymap_;
  std::unique_ptr<xkb_state, XkbDeleter> state_;  // Set whenever `keymap_` is.
  bool compose_loaded_ = false;
  std::unique_ptr<xkb_compose_state, XkbDeleter> compose_;  // Null if there are no sequences.
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_WAYLAND_XKB_KEYBOARD_HPP_
