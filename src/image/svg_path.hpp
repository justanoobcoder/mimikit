#ifndef MIMIKIT_IMAGE_SVG_PATH_HPP_
#define MIMIKIT_IMAGE_SVG_PATH_HPP_

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace mimikit {

struct SvgPoint {
  double x = 0;
  double y = 0;

  bool operator==(const SvgPoint&) const = default;
};

// Maps (x, y) to (a x + c y + e, b x + d y + f), as matrix(a b c d e f) in an SVG.
struct SvgMatrix {
  double a = 1;
  double b = 0;
  double c = 0;
  double d = 1;
  double e = 0;
  double f = 0;

  SvgPoint Map(SvgPoint point) const;
  // Returns the matrix that applies `inner` first, then this one.
  SvgMatrix Times(const SvgMatrix& inner) const;
  // Returns nothing if there is none, or if it has a number that is not finite.
  std::optional<SvgMatrix> Inverse() const;
};

struct SvgRect {
  double left = 0;
  double top = 0;
  double right = 0;
  double bottom = 0;

  double width() const { return right - left; }
  double height() const { return bottom - top; }
};

// Returns the smallest rectangle around the four mapped corners of `rect`.
SvgRect MapRect(const SvgMatrix& matrix, const SvgRect& rect);

// A path of lines and cubic curves. All its numbers are finite and at most kMaxCoordinate, as what
// is added is clamped to that.
class SvgPath {
 public:
  static constexpr double kMaxCoordinate = 1e9;

  enum class Verb : uint8_t { kMove, kLine, kCubic, kClose };  // With 1, 1, 3 and 0 points.

  // Reads the `d` of a <path>: all that comes before the first mistake. An arc whose ends are
  // almost the same point is a line.
  static SvgPath Parse(std::string_view d);
  // The radii are limited to half of the size. A size that is not positive gives an empty path.
  static SvgPath Rect(double x, double y, double width, double height, double rx, double ry);
  static SvgPath Ellipse(double cx, double cy, double rx, double ry);

  void MoveTo(SvgPoint to);
  // Without a contour to continue, these three do nothing. After Close, they start one where the
  // closed one started.
  void LineTo(SvgPoint to);
  void CubicTo(SvgPoint control1, SvgPoint control2, SvgPoint to);
  void Close();
  // Says that the last point only divides a curve, so is no vertex.
  void HideVertex() { hidden_.push_back(points_.size() - 1); }

  bool empty() const { return verbs_.empty(); }
  const std::vector<Verb>& verbs() const { return verbs_; }
  const std::vector<SvgPoint>& points() const { return points_; }
  // The indices of the points that HideVertex was called for, in their order.
  const std::vector<size_t>& hidden() const { return hidden_; }

  // Returns the exact bounds of the curves, not of their control points; nothing for a path without
  // a line or curve.
  std::optional<SvgRect> Bounds() const;

 private:
  // Returns whether a segment can be appended, after a Close by starting a new contour.
  bool Continue();

  std::vector<Verb> verbs_;
  std::vector<SvgPoint> points_;
  std::vector<size_t> hidden_;
  size_t start_ = 0;  // The point of the last move.
};

// Where a segment of a path begins or ends, which is where a marker goes.
struct SvgVertex {
  SvgPoint point{};
  // Which way the path arrives and leaves, of any length; (0, 0) where it does not.
  SvgPoint in{};
  SvgPoint out{};

  // Returns the direction halfway between the two, in radians.
  double Angle() const;
};

// Returns the vertices of a path, at most one for each verb. Where a contour is closed there is one
// more, at its start. Without `between`, only the first and the last are sure to be there, and at
// most two others, so that a long path takes no memory.
std::vector<SvgVertex> SvgPathVertices(const SvgPath& path, bool between);

// Returns `value` within `limit` of 0, and 0 for NaN.
inline double Bounded(double value, double limit = SvgPath::kMaxCoordinate) {
  return std::isnan(value) ? 0 : std::clamp(value, -limit, limit);
}
inline SvgPoint Bounded(SvgPoint point, double limit = SvgPath::kMaxCoordinate) {
  return {Bounded(point.x, limit), Bounded(point.y, limit)};
}
inline SvgPoint Add(SvgPoint a, SvgPoint b) { return {a.x + b.x, a.y + b.y}; }

// A line of points; the last is joined to the first if it is closed.
struct SvgContour {
  std::vector<SvgPoint> points{};
  bool closed = false;
};

// Maps `path` and turns its curves into lines that are nowhere further than `tolerance` from them.
// Each curve becomes at most 256 lines. Returns nothing if there would be more than `max_points`
// points, of which no memory is taken for more.
std::optional<std::vector<SvgContour>> FlattenSvgPath(const SvgPath& path, const SvgMatrix& matrix,
                                                      double tolerance,
                                                      size_t max_points = SIZE_MAX);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_PATH_HPP_
