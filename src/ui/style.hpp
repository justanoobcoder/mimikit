#ifndef MIMIKIT_UI_STYLE_HPP_
#define MIMIKIT_UI_STYLE_HPP_

#include "mimikit/color.hpp"

// The one look there is, a light one. Themes are milestone 5.
namespace mimikit::style {

inline constexpr Color kBackground{.red = 0.96F, .green = 0.96F, .blue = 0.97F};
inline constexpr Color kTextColor{.red = 0.11F, .green = 0.11F, .blue = 0.13F};
inline constexpr float kTextSize = 14;  // Pixels per em.

}  // namespace mimikit::style

#endif  // MIMIKIT_UI_STYLE_HPP_
