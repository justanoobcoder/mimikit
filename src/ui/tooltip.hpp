#ifndef MIMIKIT_UI_TOOLTIP_HPP_
#define MIMIKIT_UI_TOOLTIP_HPP_

#include <chrono>
#include <string>

#include "mimikit/geometry.hpp"
#include "text/shaper.hpp"
#include "ui/painter.hpp"

namespace mimikit {

// How long the pointer rests on a widget before its tooltip shows.
inline constexpr std::chrono::milliseconds kTooltipDelay{500};

// Draws `text` as a tooltip of a widget that is seen at `child` in a window of size `window`: below
// it, above it without room there, and moved to stay in the window. Draws nothing for an empty
// text.
void PaintTooltip(Painter& painter, Shaper& shaper, const std::string& text, const Rect& child,
                  Size window);

}  // namespace mimikit

#endif  // MIMIKIT_UI_TOOLTIP_HPP_
