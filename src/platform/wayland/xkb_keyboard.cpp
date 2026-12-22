#include "platform/wayland/xkb_keyboard.hpp"

#include <sys/mman.h>
#include <unistd.h>

#include <cstdint>
#include <cstring>
#include <optional>

#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include "core/input.hpp"

namespace mimikit {
namespace {

// Keycodes of XKB are those of evdev, which Wayland sends, plus this.
constexpr uint32_t kEvdevOffset = 8;

Key ToKey(xkb_keysym_t symbol) {
  switch (symbol) {
    case XKB_KEY_Tab:
    case XKB_KEY_ISO_Left_Tab:  // What Shift+Tab gives in most layouts.
    case XKB_KEY_KP_Tab:
      return Key::kTab;
    case XKB_KEY_Return:
    case XKB_KEY_KP_Enter:
      return Key::kEnter;
    case XKB_KEY_space:
    case XKB_KEY_KP_Space:
      return Key::kSpace;
    case XKB_KEY_Escape:
      return Key::kEscape;
    case XKB_KEY_Left:
    case XKB_KEY_KP_Left:
      return Key::kLeft;
    case XKB_KEY_Right:
    case XKB_KEY_KP_Right:
      return Key::kRight;
    case XKB_KEY_Up:
    case XKB_KEY_KP_Up:
      return Key::kUp;
    case XKB_KEY_Down:
    case XKB_KEY_KP_Down:
      return Key::kDown;
    case XKB_KEY_Home:
    case XKB_KEY_KP_Home:
      return Key::kHome;
    case XKB_KEY_End:
    case XKB_KEY_KP_End:
      return Key::kEnd;
    case XKB_KEY_Page_Up:
    case XKB_KEY_KP_Page_Up:
      return Key::kPageUp;
    case XKB_KEY_Page_Down:
    case XKB_KEY_KP_Page_Down:
      return Key::kPageDown;
    default:
      return Key::kUnknown;
  }
}

}  // namespace

void XkbKeyboard::SetKeymap(uint32_t format, int fd, uint32_t size) {
  state_.reset();
  keymap_.reset();
  void* text = MAP_FAILED;
  if (format == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
    text = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
  }
  close(fd);
  if (text == MAP_FAILED) {
    return;
  }
  // The compositor sends the whole keymap, so no installed file is read.
  if (!context_) {
    context_.reset(xkb_context_new(XKB_CONTEXT_NO_DEFAULT_INCLUDES));
  }
  if (context_) {
    const auto* chars = static_cast<const char*>(text);
    keymap_.reset(xkb_keymap_new_from_buffer(context_.get(), chars, strnlen(chars, size),
                                             XKB_KEYMAP_FORMAT_TEXT_V1,
                                             XKB_KEYMAP_COMPILE_NO_FLAGS));
  }
  munmap(text, size);
  if (keymap_) {
    state_.reset(xkb_state_new(keymap_.get()));
    if (!state_) {
      keymap_.reset();
    }
  }
}

void XkbKeyboard::UpdateModifiers(uint32_t depressed, uint32_t latched, uint32_t locked,
                                  uint32_t group) {
  if (state_) {
    xkb_state_update_mask(state_.get(), depressed, latched, locked, 0, 0, group);
  }
}

std::optional<KeyEvent> XkbKeyboard::Translate(uint32_t code, bool pressed) const {
  if (!state_) {
    return std::nullopt;
  }
  // The modifiers held, including those the layout consumed to pick the symbol: Shift+Tab is Tab
  // with shift, although shift already turned the symbol into ISO_Left_Tab.
  const auto active = [this](const char* name) {
    return xkb_state_mod_name_is_active(state_.get(), name, XKB_STATE_MODS_EFFECTIVE) > 0;
  };
  return KeyEvent{
    .key = ToKey(xkb_state_key_get_one_sym(state_.get(), code + kEvdevOffset)),
    .modifiers = {.shift = active(XKB_MOD_NAME_SHIFT),
                  .control = active(XKB_MOD_NAME_CTRL),
                  .alt = active(XKB_MOD_NAME_ALT),
                  .super = active(XKB_MOD_NAME_LOGO)},
    .pressed = pressed,
  };
}

}  // namespace mimikit
