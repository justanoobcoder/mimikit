#ifndef MIMIKIT_IMAGE_SVG_RASTER_HPP_
#define MIMIKIT_IMAGE_SVG_RASTER_HPP_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "image/svg_path.hpp"

namespace mimikit {

// A rectangle of whole pixels. Empty if a side is not positive.
struct SvgPixelRect {
  int left = 0;
  int top = 0;
  int right = 0;
  int bottom = 0;

  int width() const { return right - left; }
  int height() const { return bottom - top; }
  bool empty() const { return right <= left || bottom <= top; }
};

// How much of each pixel of `area` is covered, in rows from the top without padding.
struct SvgCoverage {
  SvgPixelRect area{};
  std::vector<uint8_t> values{};
};

enum class SvgFillRule : uint8_t { kNonZero, kEvenOdd };

// Returns the coverage of what the contours enclose, open ones closed by a line. Its area is where
// their bounds meet `clip`, so no memory is taken for what is outside. The coordinates are pixels.
// Time is linear in the area, and in the contours times the width and height of the area.
SvgCoverage FillSvgContours(std::span<const SvgContour> contours, SvgFillRule rule,
                            const SvgPixelRect& clip);

enum class SvgCap : uint8_t { kButt, kRound, kSquare };
enum class SvgJoin : uint8_t { kMiter, kRound, kBevel };

struct SvgStroke {
  double width = 1;
  SvgCap cap = SvgCap::kButt;
  SvgJoin join = SvgJoin::kMiter;
  double miter_limit = 4;
  std::vector<double> dashes{};  // Not negative. Empty, or a sum of 0, for a solid line.
  double dash_offset = 0;
};

// How many dashes a path may have. One with more is drawn as a solid line.
inline constexpr size_t kMaxSvgDashes = 100000;
// How many points an outline may have. A larger one is not made.
inline constexpr size_t kMaxSvgOutlinePoints = size_t{1} << 22;

// Returns the outline of the stroked contours, to be filled by the nonzero rule, or nothing if it
// has too many points. Arcs are nowhere further than `tolerance` from the round ones.
std::optional<std::vector<SvgContour>> StrokeSvgContours(std::span<const SvgContour> contours,
                                                         const SvgStroke& stroke, double tolerance);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_RASTER_HPP_
