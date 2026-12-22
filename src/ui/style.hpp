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

}  // namespace mimikit::style

#endif  // MIMIKIT_UI_STYLE_HPP_
