#ifndef MIMIKIT_UI_SCROLLING_HPP_
#define MIMIKIT_UI_SCROLLING_HPP_

// What Scroll and ListView share.

#include <optional>

#include "core/input.hpp"
#include "mimikit/geometry.hpp"
#include "ui/painter.hpp"
#include "ui/widget.hpp"

namespace mimikit {

// Whether `widget` or anything below it can get the keyboard focus.
bool HasFocusable(const Widget& widget);

// Returns how far to scroll a view of `height`, whose content is shown from `top` on, so that it
// shows `area` of the content, or as much of it as fits. 0 if it already does.
float RevealDistance(const Rect& area, float top, float height);

// Returns where `area` of the content is shown in `bounds`, cut off at the top and bottom, when the
// content is shown moved up by `offset`.
Rect PartInView(const Rect& area, const Rect& bounds, float offset);

// Returns how far `key` scrolls a view of `height`, or nothing if it is no arrow or page key.
std::optional<float> KeyDistance(Key key, float height);

// Draws the ring of the keyboard focus inside the edges of `bounds`.
void PaintFocusRing(Painter& painter, const Rect& bounds);

// Draws the indicator at the right edge of `bounds` for content of `height`, scrolled down by
// `offset`. Draws nothing if the content fits.
void PaintScrollIndicator(Painter& painter, const Rect& bounds, float height, float offset);

}  // namespace mimikit

#endif  // MIMIKIT_UI_SCROLLING_HPP_
