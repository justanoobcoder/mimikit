#ifndef MIMIKIT_UI_THEME_HPP_
#define MIMIKIT_UI_THEME_HPP_

#include <optional>

#include "mimikit/color.hpp"

namespace mimikit {

// How much of the text color Theme::hovered_row has.
inline constexpr float kHoveredRowPart = 0.05F;

// The colors of the widgets, chosen while painting, so that another theme only repaints.
struct Theme {
  Color background{};  // Of a window.
  Color text{};
  Color secondary_text{};
  Color disabled_text{};
  Color error{};  // Of text that says what is wrong, and the frame of an invalid field.

  Color button{};
  Color button_hovered{};
  Color button_pressed{};
  Color button_disabled{};  // Also of a disabled text field.

  Color field{};
  Color field_border{};  // Also of a checkbox and a switch, unless disabled.
  // Behind a field with FieldFrame::kOnFocus that has no focus. Translucent, to show on every
  // background, so `placeholder` is too pale on it.
  Color bare_field{};
  Color bare_field_hovered{};
  Color bare_placeholder{};
  Color track{};  // Of a slider and a progress bar, below the part that is filled.
  Color placeholder{};
  Color selection{};  // Behind selected text.

  // Around the widget that has the keyboard focus, and for marks in the accent color with nothing
  // on them. In the dark theme the accent itself is too dark for that, as white text goes on it.
  Color ring{};
  Color link{};       // Of the text of one.
  Color scrollbar{};  // Translucent.

  // Fill of a checked checkbox, a switch that is on, a primary or selected button and a selected
  // row.
  Color accent{};
  Color accent_hovered{};
  Color accent_pressed{};
  Color on_accent{};     // Text and the tick on it.
  Color knob{};          // Of a switch that is on.
  Color selected_row{};  // With RowStyle::kSidebar or kPale.
  // Laid over a row of a ListView under the pointer, wherever the list is: mostly translucent, as
  // an opaque color would not show on every background. With more of it, secondary text on a light
  // sidebar gets hard to read.
  Color hovered_row{};
  Color hovered_field{};  // Of a Select, a ShortcutField and a segment under the pointer.
  Color scrim{};          // Translucent, dims what is below a dialog.
  Color surface{};        // Background of a dialog or a popup.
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
  .secondary_text = {.red = 0.33F, .green = 0.33F, .blue = 0.36F},
  .disabled_text = {.red = 0.58F, .green = 0.58F, .blue = 0.61F},
  .error = {.red = 0.73F, .green = 0.11F, .blue = 0.11F},
  .button = {.red = 0.89F, .green = 0.89F, .blue = 0.91F},
  .button_hovered = {.red = 0.85F, .green = 0.85F, .blue = 0.88F},
  .button_pressed = {.red = 0.8F, .green = 0.8F, .blue = 0.83F},
  .button_disabled = {.red = 0.92F, .green = 0.92F, .blue = 0.93F},
  .field = {.red = 1, .green = 1, .blue = 1},
  .field_border = {.red = 0.51F, .green = 0.51F, .blue = 0.54F},
  .bare_field = {.red = 0.1F, .green = 0.1F, .blue = 0.12F, .alpha = 0.06F},
  .bare_field_hovered = {.red = 0.1F, .green = 0.1F, .blue = 0.12F, .alpha = 0.1F},
  .bare_placeholder = {.red = 0.33F, .green = 0.33F, .blue = 0.36F},
  .track = {.red = 0.82F, .green = 0.82F, .blue = 0.85F},
  .placeholder = {.red = 0.4F, .green = 0.4F, .blue = 0.44F},
  .selection = {.red = 0.72F, .green = 0.83F, .blue = 0.98F},
  .ring = {.red = 0.2F, .green = 0.44F, .blue = 0.89F},
  .link = {.red = 0.17F, .green = 0.34F, .blue = 0.66F},
  .scrollbar = {.red = 0.1F, .green = 0.1F, .blue = 0.12F, .alpha = 0.5F},
  .accent = {.red = 0.2F, .green = 0.44F, .blue = 0.89F},
  .accent_hovered = {.red = 0.18F, .green = 0.39F, .blue = 0.78F},
  .accent_pressed = {.red = 0.14F, .green = 0.31F, .blue = 0.62F},
  .on_accent = {.red = 1, .green = 1, .blue = 1},
  .knob = {.red = 1, .green = 1, .blue = 1},
  .selected_row = {.red = 0.82F, .green = 0.89F, .blue = 0.99F},
  .hovered_row = {.red = 0.11F, .green = 0.11F, .blue = 0.13F, .alpha = kHoveredRowPart},
  .hovered_field = {.red = 0.91F, .green = 0.91F, .blue = 0.93F},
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
  .secondary_text = {.red = 0.76F, .green = 0.76F, .blue = 0.78F},
  .disabled_text = {.red = 0.47F, .green = 0.47F, .blue = 0.5F},
  .error = {.red = 1, .green = 0.54F, .blue = 0.51F},
  .button = {.red = 0.23F, .green = 0.23F, .blue = 0.25F},
  .button_hovered = {.red = 0.27F, .green = 0.27F, .blue = 0.3F},
  .button_pressed = {.red = 0.31F, .green = 0.31F, .blue = 0.34F},
  .button_disabled = {.red = 0.17F, .green = 0.17F, .blue = 0.18F},
  .field = {.red = 0.16F, .green = 0.16F, .blue = 0.17F},
  .field_border = {.red = 0.47F, .green = 0.47F, .blue = 0.5F},
  .bare_field = {.red = 0.9F, .green = 0.9F, .blue = 0.92F, .alpha = 0.06F},
  .bare_field_hovered = {.red = 0.9F, .green = 0.9F, .blue = 0.92F, .alpha = 0.1F},
  .bare_placeholder = {.red = 0.76F, .green = 0.76F, .blue = 0.78F},
  .track = {.red = 0.3F, .green = 0.3F, .blue = 0.33F},
  .placeholder = {.red = 0.65F, .green = 0.65F, .blue = 0.68F},
  .selection = {.red = 0.17F, .green = 0.31F, .blue = 0.53F},
  .ring = {.red = 0.4F, .green = 0.62F, .blue = 1},
  .link = {.red = 0.69F, .green = 0.77F, .blue = 0.9F},
  .scrollbar = {.red = 0.9F, .green = 0.9F, .blue = 0.92F, .alpha = 0.42F},
  .accent = {.red = 0.22F, .green = 0.456F, .blue = 0.845F},
  .accent_hovered = {.red = 0.19F, .green = 0.4F, .blue = 0.74F},
  .accent_pressed = {.red = 0.15F, .green = 0.32F, .blue = 0.59F},
  .on_accent = {.red = 1, .green = 1, .blue = 1},
  .knob = {.red = 1, .green = 1, .blue = 1},
  .selected_row = {.red = 0.15F, .green = 0.25F, .blue = 0.42F},
  .hovered_row = {.red = 0.92F, .green = 0.92F, .blue = 0.93F, .alpha = kHoveredRowPart},
  .hovered_field = {.red = 0.2F, .green = 0.2F, .blue = 0.22F},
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

// Returns the color of the frame of a field, with the focus ring or without.
inline Color FrameColor(const Theme& theme, bool ring, bool disabled) {
  if (ring) {
    return theme.ring;
  }
  return disabled ? theme.border : theme.field_border;
}

// What an app may choose in place of the colors of a theme.
struct BaseColors {
  // Their alpha is ignored.
  std::optional<Color> background{};
  std::optional<Color> sidebar{};
  std::optional<Color> text{};
  std::optional<Color> secondary_text{};
  std::optional<Color> error{};
  std::optional<Color> card{};
  // May be translucent.
  std::optional<Color> border{};
  std::optional<Color> hovered_row{};
  std::optional<Color> selected_row{};

  bool operator==(const BaseColors&) const = default;
};

// Returns `theme` with `colors` in place of its own, which are not changed. The colors that lie on
// a new background are moved along, and the paler kinds of text follow a new text, as easy to read
// as that allows. Frames and marks still stand out, but on a sidebar only if one color can do so
// there and on the others. The text is not fitted to the sidebar.
Theme WithBase(Theme theme, const BaseColors& colors);

// Returns `theme` with `accent` in place of its own, and the colors that go with it, which are
// changed as far as text and marks need it. The accent itself is not, and neither are `colors`,
// those that WithBase gave the theme.
Theme WithAccent(Theme theme, Color accent, const BaseColors& colors = {});

// The colors of a window.
struct Themes {
  Theme window{};
  // For what lies on a fill in ThemeColor::kSidebar, if the app gave that a text color of its own.
  std::optional<Theme> sidebar{};

  bool operator==(const Themes&) const = default;
};

// What an app may choose of the colors of its windows.
struct AppColors {
  BaseColors base{};
  std::optional<Color> accent{};
  std::optional<Color> sidebar_text{};  // Its alpha is ignored.
};

// Returns the colors of the scheme with those of the app in place of their own. On a sidebar with a
// text of its own, all others go with its background and that text, and only the accent and the
// selected row are those of the app: what suits the window may not show there.
Themes ThemesOf(bool dark, const AppColors& colors);

// Returns the colors for what lies on a fill in the accent color of `theme`, such as a selected
// row: all that is not text or a mark is a shade of the accent, and marks have the color of the
// text.
Theme OnAccent(const Theme& theme);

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

// Returns the color behind selected text on `fill`, a color of the app, or without one on those of
// `theme`. It is as light or dark as `fill`, whatever the theme is.
Color SelectionOn(const Theme& theme, std::optional<Color> fill);
// Returns `color`, or as little closer to black or white as text needs to be readable on the opaque
// `fill`. Keeps the alpha, by which an app may fade the text, and which is left out of account.
Color ReadableOn(Color fill, Color color);

// Returns what `color` is in `theme`.
Color Resolve(const Theme& theme, const ThemedColor& color);
// The same for a color of text or a mark, not of a fill: ThemeColor::kAccent is then Theme::ring,
// which shows on every background of the theme.
Color ResolveMark(const Theme& theme, const ThemedColor& color);

}  // namespace mimikit

#endif  // MIMIKIT_UI_THEME_HPP_
