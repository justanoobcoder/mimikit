#include "ui/theme.hpp"

#include <variant>

#include "mimikit/color.hpp"

namespace mimikit {

Color Resolve(const Theme& theme, const ThemedColor& color) {
  if (const Color* own = std::get_if<Color>(&color.value())) {
    return *own;
  }
  switch (*std::get_if<ThemeColor>(&color.value())) {
    case ThemeColor::kText:
      break;
    case ThemeColor::kSecondaryText:
      return theme.secondary_text;
    case ThemeColor::kDisabledText:
      return theme.disabled_text;
    case ThemeColor::kAccent:
      return theme.accent;
    case ThemeColor::kOnAccent:
      return theme.on_accent;
    case ThemeColor::kBackground:
      return theme.background;
    case ThemeColor::kSidebar:
      return theme.sidebar;
    case ThemeColor::kCard:
      return theme.card;
    case ThemeColor::kBorder:
      return theme.border;
  }
  return theme.text;
}

}  // namespace mimikit
