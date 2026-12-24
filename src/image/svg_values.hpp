#ifndef MIMIKIT_IMAGE_SVG_VALUES_HPP_
#define MIMIKIT_IMAGE_SVG_VALUES_HPP_

#include <optional>
#include <string_view>

namespace mimikit {

// Readers of the values in an SVG. Those named Take... take from the start of `text`, and leave it
// as it was if what they look for is not there.

inline constexpr std::string_view kSvgSpace = " \t\r\n\f";

void SkipSvgSpace(std::string_view& text);

// Skips space with at most one comma in it, as between the numbers of a list.
void SkipSvgSeparator(std::string_view& text);

// Takes a number, such as "-.5e3". Never returns NaN or infinity: one that is too large is not a
// number, and one that is too small is 0.
std::optional<double> TakeSvgNumber(std::string_view& text);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_VALUES_HPP_
