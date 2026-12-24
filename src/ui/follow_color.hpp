#ifndef MIMIKIT_UI_FOLLOW_COLOR_HPP_
#define MIMIKIT_UI_FOLLOW_COLOR_HPP_

#include <optional>
#include <utility>

#include "mimikit/color.hpp"
#include "mimikit/prop.hpp"
#include "mimikit/signal.hpp"
#include "ui/follow.hpp"
#include "ui/widget.hpp"

namespace mimikit {

// Follows a color that the app may give `widget`, as FollowShown does. Without `color` it does
// nothing.
inline void FollowColor(Widget& widget, std::optional<Effect>& effect,
                        std::optional<Prop<ThemedColor>> color, std::optional<ThemedColor>& shown) {
  if (color) {
    FollowShown(widget, effect, *std::move(color), shown);
  }
}

}  // namespace mimikit

#endif  // MIMIKIT_UI_FOLLOW_COLOR_HPP_
