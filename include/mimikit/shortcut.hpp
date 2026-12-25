#ifndef MIMIKIT_SHORTCUT_HPP_
#define MIMIKIT_SHORTCUT_HPP_

#include <functional>
#include <string>

#include "mimikit/prop.hpp"

namespace mimikit {

// A key with the modifiers that are held with it, all others not.
struct Shortcut {
  bool control = false;
  bool alt = false;
  bool shift = false;
  bool super = false;
  // The character that the key types, in UTF-8, or "F1" to "F12". Letters are in lower case, and
  // other characters as Shift makes them: Ctrl+Shift+K has "k", and Ctrl+Shift+= has "+" on a US
  // keyboard. Or one of those that type none, for which Ctrl and Ctrl+Shift are two shortcuts:
  // "Enter", "Escape", "Backspace", "Delete", "Home", "End", "PageUp", "PageDown", "Left", "Right",
  // "Up" and "Down", also for those of the keypad. "Tab" only gets that far with a modifier other
  // than Shift, except in TextFieldOptions::shortcuts, as it moves the focus.
  std::string key{};

  bool operator==(const Shortcut&) const = default;
};

// Returns what a ShortcutField and a menu show for `shortcut`, such as "Ctrl + Alt + K".
std::string ShortcutLabel(const Shortcut& shortcut);

// What a key does in a window, a dialog or a part of them, see WindowOptions::shortcuts,
// DialogOptions::shortcuts and Shortcuts.
struct WindowShortcut {
  Shortcut keys{};
  // Called for each press, on the UI thread.
  std::function<void()> on_press{};
  // While true, the key does what it would do without this shortcut.
  Prop<bool> disabled{};
  // Whether keys that are held call `on_press` again and again, as for going through a list. They
  // stop once the shortcut is out of reach, as when `on_press` opened a dialog.
  bool repeats = false;
};

}  // namespace mimikit

#endif  // MIMIKIT_SHORTCUT_HPP_
