#ifndef MIMIKIT_UI_THEME_HPP_
#define MIMIKIT_UI_THEME_HPP_

#include <optional>

#include "mimikit/color.hpp"

namespace mimikit {

// The colors of the widgets, chosen while painting, so that another theme only repaints.
struct Theme {
  Color background{};  // Of a window.
  Color text{};
  Color secondary_text{};
  Color disabled_text{};

  Color button{};
  Color button_hovered{};
  Color button_pressed{};
  Color button_disabled{};  // Also of a disabled text field.

  Color field{};
  Color field_border{};
  Color placeholder{};
  Color selection{};  // Behind selected text.

  Color ring{};       // Around the widget that has the keyboard focus.
  Color scrollbar{};  // Translucent.

  Color accent{};  // Fill of a checked checkbox or a switch that is on.
  Color accent_hovered{};
  Color accent_pressed{};
  Color on_accent{};  // Text and the tick on it.
  Color knob{};       // Of a switch that is on.
  Color selected_row{};
  Color hovered_row{};
  Color scrim{};    // Translucent, dims what is below a dialog.
  Color surface{};  // Background of a dialog or a popup.
  Color surface_border{};
  Color shadow{};  // Translucent, below what is dragged.

  // For the app, which picks them as a ThemeColor.
  Color sidebar{};
  Color card{};
  Color border{};

  bool operator==(const Theme&) const = default;
};

inline constexpr Theme kLightTheme{
  .background = {.red = 0.96F, .green = 0.96F, .blue = 0.97F},
  .text = {.red = 0.11F, .green = 0.11F, .blue = 0.13F},
  .secondary_text = {.red = 0.38F, .green = 0.38F, .blue = 0.41F},
  .disabled_text = {.red = 0.58F, .green = 0.58F, .blue = 0.61F},
  .button = {.red = 0.89F, .green = 0.89F, .blue = 0.91F},
  .button_hovered = {.red = 0.85F, .green = 0.85F, .blue = 0.88F},
  .button_pressed = {.red = 0.77F, .green = 0.77F, .blue = 0.81F},
  .button_disabled = {.red = 0.92F, .green = 0.92F, .blue = 0.93F},
  .field = {.red = 1, .green = 1, .blue = 1},
  .field_border = {.red = 0.75F, .green = 0.75F, .blue = 0.79F},
  .placeholder = {.red = 0.5F, .green = 0.5F, .blue = 0.54F},
  .selection = {.red = 0.72F, .green = 0.83F, .blue = 0.98F},
  .ring = {.red = 0.2F, .green = 0.45F, .blue = 0.9F},
  .scrollbar = {.red = 0.1F, .green = 0.1F, .blue = 0.12F, .alpha = 0.35F},
  .accent = {.red = 0.2F, .green = 0.45F, .blue = 0.9F},
  .accent_hovered = {.red = 0.25F, .green = 0.51F, .blue = 0.94F},
  .accent_pressed = {.red = 0.15F, .green = 0.37F, .blue = 0.78F},
  .on_accent = {.red = 1, .green = 1, .blue = 1},
  .knob = {.red = 1, .green = 1, .blue = 1},
  .selected_row = {.red = 0.8F, .green = 0.87F, .blue = 0.98F},
  .hovered_row = {.red = 0.91F, .green = 0.91F, .blue = 0.93F},
  .scrim = {.red = 0, .green = 0, .blue = 0, .alpha = 0.35F},
  .surface = {.red = 1, .green = 1, .blue = 1},
  .surface_border = {.red = 0.8F, .green = 0.8F, .blue = 0.83F},
  .shadow = {.red = 0, .green = 0, .blue = 0, .alpha = 0.25F},
  .sidebar = {.red = 0.91F, .green = 0.91F, .blue = 0.93F},
  .card = {.red = 1, .green = 1, .blue = 1},
  .border = {.red = 0.86F, .green = 0.86F, .blue = 0.88F},
};

inline constexpr Theme kDarkTheme{
  .background = {.red = 0.12F, .green = 0.12F, .blue = 0.13F},
  .text = {.red = 0.92F, .green = 0.92F, .blue = 0.93F},
  .secondary_text = {.red = 0.68F, .green = 0.68F, .blue = 0.7F},
  .disabled_text = {.red = 0.47F, .green = 0.47F, .blue = 0.5F},
  .button = {.red = 0.23F, .green = 0.23F, .blue = 0.25F},
  .button_hovered = {.red = 0.27F, .green = 0.27F, .blue = 0.3F},
  .button_pressed = {.red = 0.33F, .green = 0.33F, .blue = 0.36F},
  .button_disabled = {.red = 0.17F, .green = 0.17F, .blue = 0.18F},
  .field = {.red = 0.16F, .green = 0.16F, .blue = 0.17F},
  .field_border = {.red = 0.33F, .green = 0.33F, .blue = 0.36F},
  .placeholder = {.red = 0.62F, .green = 0.62F, .blue = 0.65F},
  .selection = {.red = 0.2F, .green = 0.35F, .blue = 0.6F},
  .ring = {.red = 0.4F, .green = 0.62F, .blue = 1},
  .scrollbar = {.red = 0.9F, .green = 0.9F, .blue = 0.92F, .alpha = 0.35F},
  .accent = {.red = 0.26F, .green = 0.5F, .blue = 0.92F},
  .accent_hovered = {.red = 0.31F, .green = 0.56F, .blue = 0.95F},
  .accent_pressed = {.red = 0.2F, .green = 0.42F, .blue = 0.8F},
  .on_accent = {.red = 1, .green = 1, .blue = 1},
  .knob = {.red = 1, .green = 1, .blue = 1},
  .selected_row = {.red = 0.2F, .green = 0.31F, .blue = 0.5F},
  .hovered_row = {.red = 0.2F, .green = 0.2F, .blue = 0.22F},
  .scrim = {.red = 0, .green = 0, .blue = 0, .alpha = 0.55F},
  .surface = {.red = 0.18F, .green = 0.18F, .blue = 0.2F},
  .surface_border = {.red = 0.32F, .green = 0.32F, .blue = 0.35F},
  .shadow = {.red = 0, .green = 0, .blue = 0, .alpha = 0.6F},
  .sidebar = {.red = 0.15F, .green = 0.15F, .blue = 0.16F},
  .card = {.red = 0.17F, .green = 0.17F, .blue = 0.18F},
  .border = {.red = 0.24F, .green = 0.24F, .blue = 0.26F},
};

// Returns the color `part` of the way from `from` to `to`.
Color Mix(Color from, Color to, float part);

// Returns `color` with `part` of its alpha.
inline Color Faded(Color color, float part) {
  color.alpha *= part;
  return color;
}

// Returns `theme` with `background` in place of its own, and the colors that lie on it moved along.
Theme WithBackground(Theme theme, Color background);

// Returns `theme` with `accent` in place of its own, and the colors that go with it.
Theme WithAccent(Theme theme, Color accent);

// Returns black or white, whichever is easier to read on `fill`.
Color ColorOn(Color fill);

// The colors of a widget that the app gave a color to fill it with.
struct FillColors {
  Color normal{};
  Color hovered{};
  Color pressed{};
  // For what is drawn on `normal`: that of the theme on the accent, and otherwise black or white,
  // whichever is easier to read.
  Color on{};
};

// Returns the colors that go with `fill`. If it is translucent, `background` is what lies below it.
// The shades keep away from `text`, or without it from `on`, which is then easy to read on them
// too.
FillColors ColorsOfFill(Color fill, Color background, std::optional<Color> text);

// Returns what `color` is in `theme`.
Color Resolve(const Theme& theme, const ThemedColor& color);

}  // namespace mimikit

#endif  // MIMIKIT_UI_THEME_HPP_
