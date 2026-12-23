#include "ui/shortcut_label.hpp"

#include <string>
#include <utility>

#include "mimikit/shortcut.hpp"

namespace mimikit {
namespace {

// The name of a key on a label: "K", "F5", "Space".
std::string KeyName(const std::string& key) {
  if (key == " ") {
    return "Space";
  }
  if (key.size() == 1 && key[0] >= 'a' && key[0] <= 'z') {
    return {static_cast<char>(key[0] - 'a' + 'A')};
  }
  return key;
}

}  // namespace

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
