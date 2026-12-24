#ifndef MIMIKIT_IMAGE_SVG_GUARD_HPP_
#define MIMIKIT_IMAGE_SVG_GUARD_HPP_

#include <cstddef>
#include <expected>
#include <string>
#include <string_view>

#include "mimikit/error.hpp"

namespace mimikit {

// How deep the elements of an SVG may nest, and how many there may be, both counted as if every
// reference, such as that of a <use>, held a copy of what it points to. A <use> within a copy holds
// one more each time that lunasvg builds it. A marker counts once for each time it is drawn: at
// every shape or vertex that has it, also by inheritance. A reference of a style rule counts for
// every element that the rule may match.
// As in lunasvg, a reference back to a marker, mask or clip path that is being drawn is not
// followed.
inline constexpr int kMaxSvgDepth = 256;
inline constexpr int kMaxSvgElements = 250000;
// How much memory lunasvg may take for values that the document holds only once: those of the
// copies that <use> makes, and those that style rules and inheritance give to elements. What the
// attributes of the document take comes on top, which the size of the file limits. See
// kSvgBytesPerValue for how the memory is counted.
inline constexpr size_t kMaxSvgBytes = size_t{256} << 20;
// The longest walk through a gradient, the elements that it takes from and their stops, times the
// elements of the SVG, as lunasvg walks again for each shape that it paints.
inline constexpr size_t kMaxSvgGradientWork = size_t{1} << 22;
// How many elements that lunasvg draws into a surface of their own may be inside one another, again
// counted through references: those with an opacity below 1, a mask, or a clip path that needs one.
// Each holds up to two surfaces of the size of the whole picture while what is in it is drawn, so 8
// of them take up to 256 MiB at 2048 x 2048. Drawings rarely nest more than three.
inline constexpr int kMaxSvgLayers = 8;

// Makes an untrusted SVG safe to give to lunasvg, which loads files that <image> names and the
// installed fonts for <text> and <tspan>, never stops on an unterminated CSS comment and takes
// quadratic time for many, can crash on a <pattern>, and limits neither nesting, what <use> and
// markers expand to, nor the memory of nested layers, nor what a style sheet takes; see
// ParseSvgStyleSheet. It does not guard against the size of one mask or clip path, which lunasvg
// does not limit, nor against dashes or numbers of a path that are too many or too large. Returns
// the document with the <image>, <text>, <tspan> and <pattern> elements renamed, so that they are
// not drawn, and with arcs without length as lines, see FindClosedSvgArcs, or an Error.
std::expected<std::string, Error> GuardSvg(std::string_view svg);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_GUARD_HPP_
