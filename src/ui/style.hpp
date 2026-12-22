#ifndef MIMIKIT_UI_STYLE_HPP_
#define MIMIKIT_UI_STYLE_HPP_

#include "mimikit/color.hpp"

// The one look there is, a light one. Themes are milestone 5.
namespace mimikit::style {

inline constexpr Color kBackground{.red = 0.96F, .green = 0.96F, .blue = 0.97F};
inline constexpr Color kTextColor{.red = 0.11F, .green = 0.11F, .blue = 0.13F};
inline constexpr float kTextSize = 14;  // Pixels per em.

inline constexpr Color kButtonColor{.red = 0.89F, .green = 0.89F, .blue = 0.91F};
inline constexpr Color kButtonHoveredColor{.red = 0.85F, .green = 0.85F, .blue = 0.88F};
inline constexpr Color kButtonPressedColor{.red = 0.77F, .green = 0.77F, .blue = 0.81F};
inline constexpr Color kButtonDisabledColor{.red = 0.92F, .green = 0.92F, .blue = 0.93F};
inline constexpr Color kDisabledTextColor{.red = 0.58F, .green = 0.58F, .blue = 0.61F};
inline constexpr float kButtonRadius = 6;
// Around the label.
inline constexpr float kButtonPaddingX = 14;
inline constexpr float kButtonPaddingY = 6;

inline constexpr Color kFieldColor{.red = 1, .green = 1, .blue = 1};
inline constexpr Color kFieldBorderColor{.red = 0.75F, .green = 0.75F, .blue = 0.79F};
inline constexpr Color kPlaceholderColor{.red = 0.5F, .green = 0.5F, .blue = 0.54F};
inline constexpr Color kSelectionColor{.red = 0.72F, .green = 0.83F, .blue = 0.98F};
inline constexpr float kFieldRadius = 6;
inline constexpr float kFieldBorderWidth = 1;
// Around the text.
inline constexpr float kFieldPaddingX = 8;
inline constexpr float kFieldPaddingY = 6;
inline constexpr float kFieldWidth = 200;    // Unless the layout says otherwise.
inline constexpr float kCaretWidth = 1;      // At least one physical pixel.
inline constexpr float kUnderlineWidth = 1;  // Of a preedit.

// Around the widget that has the keyboard focus, inside its bounds.
inline constexpr Color kRingColor{.red = 0.2F, .green = 0.45F, .blue = 0.9F};
inline constexpr float kRingWidth = 2;

// How far Up and Down scroll.
inline constexpr float kScrollLine = 40;
// The indicator of the position of a Scroll, at its right edge.
inline constexpr Color kScrollbarColor{.red = 0.1F, .green = 0.1F, .blue = 0.12F, .alpha = 0.35F};
inline constexpr float kScrollbarWidth = 4;
inline constexpr float kScrollbarMargin = 2;  // Around it.
inline constexpr float kScrollbarMinLength = 24;

// The size of a ListView where the layout sets no limit.
inline constexpr float kListWidth = 200;
inline constexpr float kListHeight = 240;

}  // namespace mimikit::style

#endif  // MIMIKIT_UI_STYLE_HPP_
