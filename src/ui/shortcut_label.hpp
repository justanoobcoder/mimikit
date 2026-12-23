#ifndef MIMIKIT_UI_SHORTCUT_LABEL_HPP_
#define MIMIKIT_UI_SHORTCUT_LABEL_HPP_

#include <string>
#include <string_view>

#include "core/input.hpp"
#include "mimikit/shortcut.hpp"

namespace mimikit {

// Returns what Shortcut::key calls the key that was pressed, or an empty text for one that no
// shortcut can have. Good for as long as `event`.
std::string_view ShortcutKey(const KeyEvent& event);

// Returns how a shortcut is shown to the user: "Ctrl + Shift + K".
std::string ShortcutLabel(const Shortcut& shortcut);

}  // namespace mimikit

#endif  // MIMIKIT_UI_SHORTCUT_LABEL_HPP_
