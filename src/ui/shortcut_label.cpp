#include "ui/shortcut_label.hpp"

#include <string>
#include <string_view>
#include <utility>

#include "core/input.hpp"
#include "mimikit/shortcut.hpp"

namespace mimikit {
namespace {

// The name of a key on a label: "K", "F5", "Space".
std::string KeyName(const std::string& key) {
  if (key == " ") {
    return "Space";
  }
  if (key == "PageUp" || key == "PageDown") {
    return "Page " + key.substr(4);
  }
  if (key.size() == 1 && key[0] >= 'a' && key[0] <= 'z') {
    return {static_cast<char>(key[0] - 'a' + 'A')};
  }
  return key;
}

}  // namespace

std::string_view ShortcutKey(const KeyEvent& event) {
  // They type no character, so `symbol` does not name them.
  switch (event.key) {
    case Key::kEnter:
      return "Enter";
    case Key::kEscape:
      return "Escape";
    case Key::kTab:
      return "Tab";
    case Key::kBackspace:
      return "Backspace";
    case Key::kDelete:
      return "Delete";
    case Key::kHome:
      return "Home";
    case Key::kEnd:
      return "End";
    case Key::kPageUp:
      return "PageUp";
    case Key::kPageDown:
      return "PageDown";
    case Key::kLeft:
      return "Left";
    case Key::kRight:
      return "Right";
    case Key::kUp:
      return "Up";
    case Key::kDown:
      return "Down";
    default:
      return event.symbol;
  }
}

std::string ShortcutLabel(const Shortcut& shortcut) {
  std::string label;
  for (const auto& [held, name] :
       {std::pair{shortcut.control, "Ctrl + "}, std::pair{shortcut.alt, "Alt + "},
        std::pair{shortcut.shift, "Shift + "}, std::pair{shortcut.super, "Super + "}}) {
    if (held) {
      label += name;
    }
  }
  return label + KeyName(shortcut.key);
}

}  // namespace mimikit
