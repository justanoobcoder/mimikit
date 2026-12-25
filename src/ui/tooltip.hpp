#ifndef MIMIKIT_UI_TOOLTIP_HPP_
#define MIMIKIT_UI_TOOLTIP_HPP_

#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include "mimikit/geometry.hpp"
#include "mimikit/widgets.hpp"
#include "text/shaper.hpp"
#include "ui/painter.hpp"
#include "ui/widget.hpp"

namespace mimikit {

// How long the pointer rests on a widget before its tooltip shows.
inline constexpr std::chrono::milliseconds kTooltipDelay{500};

// Returns what a tooltip shows, for PaintTooltip: a widget that no Root holds. Null for an empty
// text.
std::unique_ptr<Widget> MakeTooltip(const std::string& text);
// The same for the tooltip of a link to `target`, which is what `of_app` returns, or without that
// function DefaultLinkTooltip.
std::unique_ptr<Widget> MakeLinkTooltip(const LinkTooltip& of_app, const std::string& target);

// Returns the start of `target`, with escapes for the characters that do not show or could make it
// look like another link, such as those that turn the direction of what follows.
std::string DefaultLinkTooltip(const std::string& target);

// Draws `content` as a tooltip of what is seen at `child` in a window of size `window`: below it,
// above it without room there, and moved to stay in the window.
void PaintTooltip(Painter& painter, Shaper& shaper, Widget& content, const Rect& child,
                  Size window);

}  // namespace mimikit

#endif  // MIMIKIT_UI_TOOLTIP_HPP_
