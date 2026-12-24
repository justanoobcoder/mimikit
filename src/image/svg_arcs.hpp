#ifndef MIMIKIT_IMAGE_SVG_ARCS_HPP_
#define MIMIKIT_IMAGE_SVG_ARCS_HPP_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace mimikit {

// Turns the arcs in the `d` of a path into cubic curves. plutovg 1.3.3 must not see any: when the
// ends of one round to the same point, it divides by 0, never gets through the path and takes all
// memory. Returns nothing if there is no arc, else the path up to its first mistake, where plutovg
// stops too. Gives up once the result is longer than `max_bytes`, and returns that much.
std::optional<std::string> ReplaceSvgArcs(std::string_view path, size_t max_bytes);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_ARCS_HPP_
