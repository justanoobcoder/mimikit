#include "image/svg_raster.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace mimikit {
namespace {

// Far beyond any pixel, and small enough that differences and products stay finite.
constexpr double kMaxFillCoordinate = 1e30;
constexpr double kMaxStrokeCoordinate = 1e12;
constexpr double kMaxStrokeWidth = 2 * SvgPath::kMaxCoordinate;
constexpr double kMaxMiterLimit = 1e6;
constexpr int kMaxArcSteps = 1 << 16;

SvgPoint Bounded(SvgPoint point, double limit) {
  const auto bound = [limit](double value) {
    return std::isnan(value) ? 0 : std::clamp(value, -limit, limit);
  };
  return {bound(point.x), bound(point.y)};
}

SvgPoint Add(SvgPoint a, SvgPoint b) { return {a.x + b.x, a.y + b.y}; }
SvgPoint Subtract(SvgPoint a, SvgPoint b) { return {a.x - b.x, a.y - b.y}; }
SvgPoint Times(SvgPoint a, double factor) { return {a.x * factor, a.y * factor}; }
double Distance(SvgPoint a, SvgPoint b) { return std::hypot(b.x - a.x, b.y - a.y); }

// Gathers for each pixel of an area what the edges add to the winding number from there on to the
// right, so that the sum of a row up to a pixel is the winding number averaged over that pixel.
class Accumulator {
 public:
  Accumulator(int width, int height)
      : width_(width),
        height_(height),
        // Two more cells in each row, for edges on the right side of the area.
        stride_(static_cast<size_t>(width) + 2),
        cells_(stride_ * static_cast<size_t>(height)) {}

  // Takes an edge in pixels from the top left corner of the area.
  void Edge(SvgPoint from, SvgPoint to) {
    float direction = 1;
    if (from.y > to.y) {
      std::swap(from, to);
      direction = -1;
    }
    const double top = std::max(from.y, 0.0);
    const double bottom = std::min(to.y, static_cast<double>(height_));
    if (!(top < bottom)) {
      return;
    }
    const auto x_at = [&](double y) {
      return from.x + ((y - from.y) / (to.y - from.y) * (to.x - from.x));
    };
    // Split where it crosses the sides: left of the area it counts as an edge on its left side,
    // and right of it as one on its right side, where nothing is read.
    std::array<double, 4> splits{top};
    int count = 1;
    for (const double side : {0.0, static_cast<double>(width_)}) {
      if ((from.x - side) * (to.x - side) < 0) {
        const double y = from.y + ((side - from.x) / (to.x - from.x) * (to.y - from.y));
        if (y > top && y < bottom) {
          splits[count++] = y;
        }
      }
    }
    std::sort(splits.begin(), splits.begin() + count);
    splits[count] = bottom;
    for (int i = 0; i < count; ++i) {
      const double middle = x_at((splits[i] + splits[i + 1]) / 2);
      const double right = width_;
      const bool outside = middle <= 0 || middle >= right;
      const double x0 = std::clamp(outside ? middle : x_at(splits[i]), 0.0, right);
      const double x1 = std::clamp(outside ? middle : x_at(splits[i + 1]), 0.0, right);
      Piece({x0, splits[i]}, {x1, splits[i + 1]}, direction);
    }
  }

  std::vector<uint8_t> Coverage(SvgFillRule rule) const {
    std::vector<uint8_t> values(static_cast<size_t>(width_) * static_cast<size_t>(height_));
    size_t next = 0;
    for (size_t row = 0; row < cells_.size(); row += stride_) {
      double sum = 0;
      for (int x = 0; x < width_; ++x) {
        sum += cells_[row + static_cast<size_t>(x)];
        double value = std::abs(sum);
        if (rule == SvgFillRule::kEvenOdd) {
          value = std::fmod(value, 2.0);
          value = value > 1 ? 2 - value : value;
        }
        // Never negative, so this rounds to the nearest.
        // NOLINTNEXTLINE(bugprone-incorrect-roundings): std::lround is a call for each pixel.
        values[next++] = static_cast<uint8_t>((std::min(value, 1.0) * 255) + 0.5);
      }
    }
    return values;
  }

 private:
  // Takes a part of an edge that goes down and lies within the area.
  void Piece(SvgPoint from, SvgPoint to, float direction) {
    if (!(from.y < to.y)) {
      return;
    }
    const double slope = (to.x - from.x) / (to.y - from.y);
    const double right = width_;
    double y = from.y;
    double x = from.x;
    for (int row = static_cast<int>(from.y); y < to.y; ++row) {
      const double next_y = std::min(to.y, row + 1.0);
      const double next_x =
        next_y == to.y ? to.x : std::clamp(from.x + ((next_y - from.y) * slope), 0.0, right);
      Span(static_cast<size_t>(row), x, next_x, direction * static_cast<float>(next_y - y));
      y = next_y;
      x = next_x;
    }
  }

  // Adds the part of an edge within one row, which goes `dy` down between `x0` and `x1`.
  void Span(size_t row, double x0, double x1, float dy) {
    float* cells = &cells_[row * stride_];
    const double low = std::min(x0, x1);
    const double high = std::max(x0, x1);
    const int first = static_cast<int>(low);
    const int last = static_cast<int>(high);
    double done = 0;  // The part of `dy` in the cells before.
    for (int cell = first; cell <= last; ++cell) {
      const double start = std::max(low, static_cast<double>(cell));
      const double end = std::min(high, cell + 1.0);
      const double reached = cell == last ? 1 : (end - low) / (high - low);
      const auto part = dy * static_cast<float>(reached - done);
      done = reached;
      // How much of the pixel is left of the edge, which counts for the next one.
      const auto left = static_cast<float>(((start + end) / 2) - cell);
      cells[cell] += part * (1 - left);
      cells[cell + 1] += part * left;
    }
  }

  int width_;
  int height_;
  size_t stride_;
  std::vector<float> cells_;
};

// A piece of a contour to outline: a whole one, or a dash of one.
struct Line {
  std::vector<SvgPoint> points{};
  bool closed = false;
  // Which way the path goes at a line of one point, for its square cap.
  SvgPoint direction{1, 0};
};

// Returns the points without those that are next to the one before, whose direction would be that
// of rounding errors.
std::vector<SvgPoint> Distinct(std::span<const SvgPoint> points, bool closed, double nearest) {
  std::vector<SvgPoint> distinct;
  distinct.reserve(points.size());
  for (const SvgPoint point : points) {
    const SvgPoint bounded = Bounded(point, kMaxStrokeCoordinate);
    if (distinct.empty() || Distance(distinct.back(), bounded) > nearest) {
      distinct.push_back(bounded);
    }
  }
  while (closed && distinct.size() > 1 && Distance(distinct.back(), distinct.front()) <= nearest) {
    distinct.pop_back();
  }
  return distinct;
}

// Cuts lines into dashes. The pattern starts anew at each line.
class Dasher {
 public:
  // Returns nothing if the pattern draws a solid line. `length` is that of all the lines.
  static std::optional<Dasher> Create(const SvgStroke& stroke, double length, double nearest) {
    Dasher dasher;
    double sum = 0;
    // An odd count is repeated, to have a gap for each dash.
    const size_t repeats = stroke.dashes.size() % 2 == 0 ? 1 : 2;
    for (size_t i = 0; i < repeats; ++i) {
      for (const double dash : stroke.dashes) {
        if (!(dash >= 0)) {
          return std::nullopt;
        }
        dasher.pattern_.push_back(std::min(dash, 1e15));
        sum += dasher.pattern_.back();
      }
    }
    // Compared as products, as the quotient of a tiny sum is huge.
    const double pairs = static_cast<double>(dasher.pattern_.size()) / 2;
    if (!(sum > 0) || !(length * pairs <= static_cast<double>(kMaxSvgDashes) * sum)) {
      return std::nullopt;
    }
    double phase = std::isfinite(stroke.dash_offset) ? std::fmod(stroke.dash_offset, sum) : 0;
    if (phase < 0) {
      phase += sum;
    }
    size_t index = 0;
    // A dash of no length at the phase stays, to give its dot.
    while (index + 1 < dasher.pattern_.size() &&
           (phase > dasher.pattern_[index] || (phase == dasher.pattern_[index] && phase > 0))) {
      phase -= dasher.pattern_[index];
      ++index;
    }
    dasher.first_index_ = index;
    dasher.first_left_ = std::max(0.0, dasher.pattern_[index] - phase);
    dasher.nearest_ = nearest;
    return dasher;
  }

  // Appends the dashes of `line`. Returns false if there are too many in all.
  bool Cut(const Line& line, std::vector<Line>& dashes) {
    index_ = first_index_;
    left_ = first_left_;
    const size_t first_dash = dashes.size();
    const bool starts_on = On();
    Line dash;
    dash.points = {line.points.front()};
    if (starts_on && !Count()) {
      return false;
    }
    const size_t count = line.points.size();
    // Each point but the last starts a segment, and a closed line has one more back to the first.
    size_t segments = line.closed ? count : count - 1;
    if (count < 2) {
      segments = 0;
    }
    for (size_t i = 0; i < segments; ++i) {
      const SvgPoint from = line.points[i];
      const SvgPoint to = line.points[(i + 1) % count];
      const double length = Distance(from, to);
      const SvgPoint direction = Times(Subtract(to, from), 1 / length);
      if (On() && dash.points.size() == 1) {
        dash.direction = direction;
      }
      double at = 0;
      // At the very end of the line, no new dash or gap begins.
      while (left_ < length - at || (left_ == length - at && i + 1 < segments)) {
        at += left_;
        const SvgPoint point = Add(from, Times(direction, at));
        if (On()) {
          dash.points.push_back(point);
          dashes.push_back(std::exchange(dash, {}));
        }
        index_ = (index_ + 1) % pattern_.size();
        left_ = pattern_[index_];
        if (On()) {
          dash = Line{.points = {point}, .direction = direction};
          if (!Count()) {
            return false;
          }
        }
      }
      left_ -= length - at;
      if (On()) {
        dash.points.push_back(to);
      }
    }
    if (!On()) {
      return true;
    }
    if (line.closed && starts_on && segments > 0) {
      if (dashes.size() == first_dash) {
        dashes.push_back(line);  // One dash all around.
        return true;
      }
      // The dash at the end goes on into the one at the start.
      Line& first = dashes[first_dash];
      dash.points.insert(dash.points.end(), first.points.begin() + 1, first.points.end());
      first = std::move(dash);
      return true;
    }
    // A dash that has only just begun at the end is not one, unless it is meant to have no length.
    const bool only_begun = segments > 0 && pattern_[index_] > 0 &&
                            Distance(dash.points.front(), dash.points.back()) <= nearest_;
    if (!only_begun) {
      dashes.push_back(std::move(dash));
    }
    return true;
  }

 private:
  bool On() const { return index_ % 2 == 0; }
  bool Count() { return ++count_ <= kMaxSvgDashes; }

  std::vector<double> pattern_;
  double nearest_ = 0;
  size_t first_index_ = 0;
  double first_left_ = 0;
  size_t index_ = 0;
  double left_ = 0;  // Of the current dash or gap.
  size_t count_ = 0;
};

// Makes the polygons of a stroke. All of them turn the same way, so that the nonzero rule fills
// what is in any of them.
class Stroker {
 public:
  Stroker(const SvgStroke& stroke, double tolerance)
      : cap_(stroke.cap),
        join_(stroke.join),
        miter_limit_(std::min(stroke.miter_limit, kMaxMiterLimit)),
        half_(std::min(stroke.width, kMaxStrokeWidth) / 2) {
    // The angle of a chord that is `tolerance` from its arc.
    const double sagitta = tolerance > 0 ? tolerance / half_ : 1e-4;
    step_ = std::clamp(2 * std::acos(std::max(0.0, 1 - sagitta)), 1e-6, std::numbers::pi / 2);
  }

  // Adds the outline of a line of distinct points. Returns false if there are too many points.
  bool Add(const Line& line) {
    if (line.points.size() < 2) {
      Dot(line.points.front(), line.direction);
    } else if (line.closed) {
      // Two loops of opposite direction, with the stroke between them.
      std::vector<SvgPoint> points = line.points;
      for (const bool first : {true, false}) {
        if (!Side(points, true, first)) {
          return false;
        }
        Finish();
        std::reverse(points.begin(), points.end());
      }
    } else {
      // One side, a cap, the other side on the way back, a cap.
      std::vector<SvgPoint> points = line.points;
      for (const bool first : {true, false}) {
        if (!Side(points, false, first)) {
          return false;
        }
        const size_t last = points.size() - 1;
        Cap(points[last], Direction(points[last - 1], points[last]));
        std::reverse(points.begin(), points.end());
      }
      Finish();
    }
    return count_ + contour_.size() <= kMaxSvgOutlinePoints;
  }

  std::vector<SvgContour> Take() { return std::move(outline_); }

 private:
  static SvgPoint Direction(SvgPoint from, SvgPoint to) {
    return Times(Subtract(to, from), 1 / Distance(from, to));
  }

  SvgPoint Normal(SvgPoint direction) const { return {-direction.y * half_, direction.x * half_}; }

  void Point(SvgPoint point) { contour_.push_back(point); }

  void Finish() {
    if (!contour_.empty()) {
      count_ += contour_.size();
      outline_.push_back({.points = std::move(contour_), .closed = true});
      contour_ = {};
    }
  }

  // Adds the offset of the points to the side that Normal gives. `first` tells the two sides apart
  // where the path turns right back, so that only one of them goes around.
  bool Side(std::span<const SvgPoint> points, bool closed, bool first) {
    const size_t count = points.size();
    if (!closed) {
      Point(mimikit::Add(points[0], Normal(Direction(points[0], points[1]))));
    }
    for (size_t i = closed ? 0 : 1; i < (closed ? count : count - 1); ++i) {
      Join(points[(i + count - 1) % count], points[i], points[(i + 1) % count], first);
      if (count_ + contour_.size() > kMaxSvgOutlinePoints) {
        return false;
      }
    }
    if (!closed) {
      Point(
        mimikit::Add(points[count - 1], Normal(Direction(points[count - 2], points[count - 1]))));
    }
    return true;
  }

  void Join(SvgPoint from, SvgPoint at, SvgPoint to, bool first) {
    const SvgPoint in = Direction(from, at);
    const SvgPoint out = Direction(at, to);
    const double cross = (in.x * out.y) - (in.y * out.x);
    const double dot = (in.x * out.x) + (in.y * out.y);
    const SvgPoint before = Normal(in);
    const SvgPoint after = Normal(out);
    if (cross == 0 && dot > 0) {
      Point(mimikit::Add(at, before));
      return;
    }
    if (cross > 0 || (cross == 0 && !first)) {
      // The inner side. Where both segments are long enough, their offsets meet in one point. It
      // takes the same half of a segment at most from each end.
      const double shortest = std::min(Distance(from, at), Distance(at, to));
      if (1 + dot > 1e-12 && half_ * std::abs(cross) <= (1 + dot) * shortest / 2) {
        Point(mimikit::Add(at, Times(mimikit::Add(before, after), 1 / (1 + dot))));
        return;
      }
      // Else going through the point itself keeps the winding right, though the pixels on the edge
      // where the segments then overlap get a bit too much.
      Point(mimikit::Add(at, before));
      Point(at);
      Point(mimikit::Add(at, after));
      return;
    }
    // The miter is 1 / cos(turn / 2) half widths long, which is sqrt(2 / (1 + dot)).
    if (join_ == SvgJoin::kMiter && 1 + dot > 1e-12 &&
        miter_limit_ * miter_limit_ * (1 + dot) >= 2) {
      Point(mimikit::Add(at, Times(mimikit::Add(before, after), 1 / (1 + dot))));
      return;
    }
    Point(mimikit::Add(at, before));
    if (join_ == SvgJoin::kRound) {
      Arc(at, before, std::atan2(std::abs(cross), dot));
    }
    Point(mimikit::Add(at, after));
  }

  // Adds the points between the ends of the arc that starts at `center` + `from`.
  void Arc(SvgPoint center, SvgPoint from, double angle) {
    const double wanted = std::ceil(angle / step_);
    const int steps = wanted < kMaxArcSteps ? std::max(1, static_cast<int>(wanted)) : kMaxArcSteps;
    for (int i = 1; i < steps; ++i) {
      // Negative, as all polygons turn that way.
      const double turned = -angle * i / steps;
      const double cos = std::cos(turned);
      const double sin = std::sin(turned);
      Point(
        {center.x + (from.x * cos) - (from.y * sin), center.y + (from.x * sin) + (from.y * cos)});
    }
  }

  // Adds what joins the two sides at the end `at`, where the path goes `direction`.
  void Cap(SvgPoint at, SvgPoint direction) {
    const SvgPoint normal = Normal(direction);
    if (cap_ == SvgCap::kSquare) {
      const SvgPoint end = mimikit::Add(at, Times(direction, half_));
      Point(mimikit::Add(end, normal));
      Point(Subtract(end, normal));
    } else if (cap_ == SvgCap::kRound) {
      Arc(at, normal, std::numbers::pi);
    }
  }

  // Draws a line of no length: its two caps.
  void Dot(SvgPoint at, SvgPoint direction) {
    if (cap_ == SvgCap::kButt) {
      return;
    }
    const SvgPoint normal = Normal(direction);
    const SvgPoint back = Times(direction, -1);
    Point(mimikit::Add(at, normal));
    Cap(at, direction);
    Point(Subtract(at, normal));
    Cap(at, back);
    Finish();
  }

  SvgCap cap_;
  SvgJoin join_;
  double miter_limit_;
  double half_;
  double step_ = 0;
  std::vector<SvgContour> outline_;
  std::vector<SvgPoint> contour_;
  size_t count_ = 0;  // The points in `outline_`.
};

}  // namespace

SvgCoverage FillSvgContours(std::span<const SvgContour> contours, SvgFillRule rule,
                            const SvgPixelRect& clip) {
  SvgRect bounds{.left = kMaxFillCoordinate,
                 .top = kMaxFillCoordinate,
                 .right = -kMaxFillCoordinate,
                 .bottom = -kMaxFillCoordinate};
  for (const SvgContour& contour : contours) {
    for (const SvgPoint point : contour.points) {
      const SvgPoint bounded = Bounded(point, kMaxFillCoordinate);
      bounds.left = std::min(bounds.left, bounded.x);
      bounds.top = std::min(bounds.top, bounded.y);
      bounds.right = std::max(bounds.right, bounded.x);
      bounds.bottom = std::max(bounds.bottom, bounded.y);
    }
  }
  if (clip.empty() || !(bounds.left < clip.right) || !(bounds.right > clip.left) ||
      !(bounds.top < clip.bottom) || !(bounds.bottom > clip.top)) {
    return {};
  }
  // Each is within the clip, so it fits in an int.
  const SvgPixelRect area{
    .left = static_cast<int>(std::max(std::floor(bounds.left), static_cast<double>(clip.left))),
    .top = static_cast<int>(std::max(std::floor(bounds.top), static_cast<double>(clip.top))),
    .right = static_cast<int>(std::min(std::ceil(bounds.right), static_cast<double>(clip.right))),
    .bottom =
      static_cast<int>(std::min(std::ceil(bounds.bottom), static_cast<double>(clip.bottom)))};
  if (area.empty()) {
    return {};
  }
  Accumulator accumulator(area.width(), area.height());
  const auto local = [&area](SvgPoint point) {
    const SvgPoint bounded = Bounded(point, kMaxFillCoordinate);
    return SvgPoint{bounded.x - area.left, bounded.y - area.top};
  };
  for (const SvgContour& contour : contours) {
    if (contour.points.size() < 2) {
      continue;
    }
    SvgPoint from = local(contour.points.back());
    for (const SvgPoint point : contour.points) {
      const SvgPoint to = local(point);
      accumulator.Edge(from, to);
      from = to;
    }
  }
  return {.area = area, .values = accumulator.Coverage(rule)};
}

std::optional<std::vector<SvgContour>> StrokeSvgContours(std::span<const SvgContour> contours,
                                                         const SvgStroke& stroke,
                                                         double tolerance) {
  if (!(stroke.width / 2 > 0)) {
    return std::vector<SvgContour>{};
  }
  // Much less than can be seen, and never so little that dividing by a length would overflow.
  const double nearest = tolerance > 1e-9 ? tolerance / 1000 : 1e-12;
  std::vector<Line> lines;
  double length = 0;
  for (const SvgContour& contour : contours) {
    Line line{.points = Distinct(contour.points, contour.closed, nearest),
              .closed = contour.closed};
    if (line.points.empty()) {
      continue;
    }
    for (size_t i = 1; i < line.points.size(); ++i) {
      length += Distance(line.points[i - 1], line.points[i]);
    }
    if (line.closed) {
      length += Distance(line.points.back(), line.points.front());
    }
    lines.push_back(std::move(line));
  }
  if (std::optional<Dasher> dasher = Dasher::Create(stroke, length, nearest)) {
    std::vector<Line> dashes;
    if (std::ranges::all_of(lines, [&](const Line& line) { return dasher->Cut(line, dashes); })) {
      // A boundary next to a vertex leaves points next to each other.
      for (Line& dash : dashes) {
        dash.points = Distinct(dash.points, dash.closed, nearest);
      }
      lines = std::move(dashes);
    }
  }
  Stroker stroker(stroke, tolerance);
  for (const Line& line : lines) {
    if (!stroker.Add(line)) {
      return std::nullopt;
    }
  }
  return stroker.Take();
}

}  // namespace mimikit
