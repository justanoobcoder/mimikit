#include "platform/wayland/xkb_keyboard.hpp"

#include <sys/mman.h>
#include <unistd.h>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <utility>

#include <wayland-client.h>
#include <xkbcommon/xkbcommon-compose.h>
#include <xkbcommon/xkbcommon.h>

#include "core/input.hpp"
#include "text/unicode.hpp"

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
    case XKB_KEY_BackSpace:
      return Key::kBackspace;
    case XKB_KEY_Delete:
    case XKB_KEY_KP_Delete:
      return Key::kDelete;
    case XKB_KEY_Menu:
      return Key::kMenu;
    case XKB_KEY_F10:
      return Key::kF10;
    case XKB_KEY_a:
    case XKB_KEY_A:
      return Key::kA;
    case XKB_KEY_c:
    case XKB_KEY_C:
      return Key::kC;
    case XKB_KEY_v:
    case XKB_KEY_V:
      return Key::kV;
    case XKB_KEY_x:
    case XKB_KEY_X:
      return Key::kX;
    case XKB_KEY_y:
    case XKB_KEY_Y:
      return Key::kY;
    case XKB_KEY_z:
    case XKB_KEY_Z:
      return Key::kZ;
    default:
      return Key::kUnknown;
  }
}

// The shortcut letter that some layout has on `keycode` without any modifier.
Key ShortcutLetter(xkb_keymap* keymap, xkb_keycode_t keycode) {
  const xkb_layout_index_t layouts = xkb_keymap_num_layouts_for_key(keymap, keycode);
  for (xkb_layout_index_t layout = 0; layout < layouts; ++layout) {
    const xkb_keysym_t* symbols = nullptr;
    if (xkb_keymap_key_get_syms_by_level(keymap, keycode, layout, 0, &symbols) == 1) {
      const Key key = ToKey(symbols[0]);
      if (key >= Key::kA && key <= Key::kZ) {
        return key;
      }
    }
  }
  return Key::kUnknown;
}

// What the key types, unless that is a control character.
std::string Text(xkb_state* state, xkb_keycode_t keycode) {
  const int length = xkb_state_key_get_utf8(state, keycode, nullptr, 0);
  if (length <= 0) {
    return {};
  }
  std::string text(static_cast<size_t>(length), '\0');
  xkb_state_key_get_utf8(state, keycode, text.data(), text.size() + 1);
  return IsControl(DecodeUtf8(text).code_points.front()) ? std::string() : text;
}

// See KeyEvent::symbol.
std::string ShortcutSymbol(xkb_keysym_t symbol) {
  if (symbol >= XKB_KEY_F1 && symbol <= XKB_KEY_F12) {
    return "F" + std::to_string(symbol - XKB_KEY_F1 + 1);
  }
  std::array<char, 8> text{};  // Enough for any code point, with the terminating zero.
  if (xkb_keysym_to_utf8(xkb_keysym_to_lower(symbol), text.data(), text.size()) <= 0) {
    return {};
  }
  return IsControl(DecodeUtf8(text.data()).code_points.front()) ? std::string() : text.data();
}

// Whether a sequence starts with it: a dead key or Compose. Some locales have sequences of other
// keys, but to know them the table would be read for the first key of any kind.
bool StartsSequence(xkb_keysym_t symbol) {
  return symbol == XKB_KEY_Multi_key ||
         (symbol >= XKB_KEY_dead_grave && symbol <= XKB_KEY_dead_longsolidusoverlay);
}

// The locale for text, as setlocale would choose it, which an app need not have called.
const char* TextLocale() {
  for (const char* name : {"LC_ALL", "LC_CTYPE", "LANG"}) {
    const char* value = std::getenv(name);
    if (value != nullptr && *value != '\0') {
      return value;
    }
  }
  return "C";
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
  const xkb_keycode_t keycode = code + kEvdevOffset;
  const xkb_keysym_t symbol = xkb_state_key_get_one_sym(state_.get(), keycode);
  KeyEvent event{.key = ToKey(symbol), .modifiers = modifiers(), .pressed = pressed};
  const bool command = HasCommandModifier(event.modifiers);
  // A Latin layout keeps its own symbols, or Ctrl+J of Dvorak would copy as Ctrl+C of US.
  const bool ascii = symbol >= XKB_KEY_space && symbol <= XKB_KEY_asciitilde;
  if (command && event.key == Key::kUnknown && !ascii) {
    event.key = ShortcutLetter(keymap_.get(), keycode);
  }
  if (pressed) {
    event.symbol = ShortcutSymbol(symbol);
  }
  if (pressed && !command) {
    event.text = Text(state_.get(), keycode);
  }
  return event;
}

void XkbKeyboard::LoadCompose() {
  if (std::exchange(compose_loaded_, true)) {
    return;
  }
  // It finds the user's own file too.
  std::unique_ptr<xkb_compose_table, XkbDeleter> table;
  for (const char* locale : {TextLocale(), "en_US.UTF-8"}) {
    table.reset(
      xkb_compose_table_new_from_locale(context_.get(), locale, XKB_COMPOSE_COMPILE_NO_FLAGS));
    if (table) {
      compose_.reset(xkb_compose_state_new(table.get(), XKB_COMPOSE_STATE_NO_FLAGS));
      return;
    }
  }
}

void XkbKeyboard::Compose(uint32_t code, KeyEvent& event) {
  if (HasCommandModifier(event.modifiers)) {
    return;
  }
  const xkb_keysym_t symbol = xkb_state_key_get_one_sym(state_.get(), code + kEvdevOffset);
  if (StartsSequence(symbol)) {
    LoadCompose();
  }
  if (!compose_) {
    return;
  }
  const auto type = [&event](std::string text, std::string name) {
    event.key = Key::kUnknown;
    event.text = std::move(text);
    event.symbol = std::move(name);
  };
  const bool composing = xkb_compose_state_get_status(compose_.get()) == XKB_COMPOSE_COMPOSING;
  // A key held down adds nothing to a sequence.
  if (event.repeated) {
    if (composing) {
      type({}, {});
    }
    return;
  }
  // Modifiers are ignored: Shift may be needed for the next key.
  if (xkb_compose_state_feed(compose_.get(), symbol) == XKB_COMPOSE_FEED_IGNORED) {
    return;
  }
  switch (xkb_compose_state_get_status(compose_.get())) {
    case XKB_COMPOSE_NOTHING:
      break;
    case XKB_COMPOSE_COMPOSING:
      type({}, {});
      break;
    case XKB_COMPOSE_COMPOSED: {
      std::array<char, 256> text{};  // The longest one that a table can hold.
      xkb_compose_state_get_utf8(compose_.get(), text.data(), text.size());
      type(text.data(), ShortcutSymbol(xkb_compose_state_get_one_sym(compose_.get())));
      break;
    }
    case XKB_COMPOSE_CANCELLED:
      // These take back the sequence and nothing else.
      if (event.key == Key::kBackspace || event.key == Key::kEscape) {
        type({}, {});
      }
      break;
  }
}

void XkbKeyboard::ResetCompose() {
  if (compose_) {
    xkb_compose_state_reset(compose_.get());
  }
}

bool XkbKeyboard::Repeats(uint32_t code) const {
  return keymap_ && xkb_keymap_key_repeats(keymap_.get(), code + kEvdevOffset) != 0;
}

KeyModifiers XkbKeyboard::modifiers() const {
  if (!state_) {
    return {};
  }
  // The modifiers held, including those the layout consumed to pick the symbol: Shift+Tab is Tab
  // with shift, although shift already turned the symbol into ISO_Left_Tab.
  const auto active = [this](const char* name) {
    return xkb_state_mod_name_is_active(state_.get(), name, XKB_STATE_MODS_EFFECTIVE) > 0;
  };
  return {.shift = active(XKB_MOD_NAME_SHIFT),
          .control = active(XKB_MOD_NAME_CTRL),
          .alt = active(XKB_MOD_NAME_ALT),
          .super = active(XKB_MOD_NAME_LOGO)};
}

}  // namespace mimikit
