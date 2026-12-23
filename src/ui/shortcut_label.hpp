#ifndef MIMIKIT_UI_SHORTCUT_LABEL_HPP_
#define MIMIKIT_UI_SHORTCUT_LABEL_HPP_

#include <string>

#include "mimikit/shortcut.hpp"

namespace mimikit {

// Returns how a shortcut is shown to the user: "Ctrl + Shift + K".
std::string ShortcutLabel(const Shortcut& shortcut);

}  // namespace mimikit

#endif  // MIMIKIT_UI_SHORTCUT_LABEL_HPP_
