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

// Follows a color that the app may give `widget`, for as long as `effect` lives: writes it to
// `shown`, which must outlive `effect`, and repaints. Without `color` it does nothing.
inline void FollowColor(Widget& widget, std::optional<Effect>& effect,
                        std::optional<Prop<ThemedColor>> color, std::optional<ThemedColor>& shown) {
  if (color) {
    Follow(effect, *std::move(color), [&widget, &shown](const ThemedColor& value) {
      if (value != shown) {
        shown = value;
        widget.RequestPaint();
      }
    });
  }
}

}  // namespace mimikit

#endif  // MIMIKIT_UI_FOLLOW_COLOR_HPP_
