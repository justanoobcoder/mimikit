#ifndef MIMIKIT_IMAGE_SVG_ARCS_HPP_
#define MIMIKIT_IMAGE_SVG_ARCS_HPP_

#include <string_view>
#include <vector>

namespace mimikit {

// Finds the arcs in the `d` of a path that end where they start, or so close to it that rounding
// can make it the same point. plutovg 1.3.3 divides by the distance and then never gets through the
// path, while it takes all memory. Returns the first radius of each, as a view into `path`: with
// all its digits set to 0, plutovg draws a line instead.
std::vector<std::string_view> FindClosedSvgArcs(std::string_view path);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_ARCS_HPP_
