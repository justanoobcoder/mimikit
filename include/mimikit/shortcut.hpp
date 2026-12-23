#ifndef MIMIKIT_SHORTCUT_HPP_
#define MIMIKIT_SHORTCUT_HPP_

#include <functional>
#include <string>

namespace mimikit {

// A key with the modifiers that are held with it, all others not.
struct Shortcut {
  bool control = false;
  bool alt = false;
  bool shift = false;
  bool super = false;
  // The character that the key types, in UTF-8, or "F1" to "F12". Letters are in lower case, and
  // other characters as Shift makes them: Ctrl+Shift+K has "k", and Ctrl+Shift+= has "+" on a US
  // keyboard. Or "Enter", for Enter and that of the keypad, which types none: Ctrl+Enter and
  // Ctrl+Shift+Enter are two shortcuts.
  std::string key{};

  bool operator==(const Shortcut&) const = default;
};

// What a key does anywhere in a window or a dialog, see WindowOptions::shortcuts and
// DialogOptions::shortcuts.
struct WindowShortcut {
  Shortcut keys{};
  // Called once for each press, however long the keys are held, on the UI thread.
  std::function<void()> on_press{};
};

}  // namespace mimikit

#endif  // MIMIKIT_SHORTCUT_HPP_
