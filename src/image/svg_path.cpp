#include "image/svg_path.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "image/svg_values.hpp"

namespace mimikit {
namespace {

constexpr int kMaxLinesPerCurve = 256;
// How far the control points of a quarter of a circle are from its ends, in radii.
constexpr double kQuarterHandle = 0.5522847498307936;

// Returns `from` + `factor` * (`to` - `from`).
SvgPoint Toward(SvgPoint from, SvgPoint to, double factor) {
  return {from.x + (factor * (to.x - from.x)), from.y + (factor * (to.y - from.y))};
}

struct Arc {
  double rx = 0;
  double ry = 0;
  double degrees = 0;  // The rotation of the x axis of the ellipse.
  bool large = false;
  bool sweep = false;
};

// Appends the arc from `from`, the current point, to `to`: "Elliptical arc implementation notes" of
// SVG. All the conditions for a line are written so that NaN and infinity meet them.
void AppendArc(SvgPath& path, SvgPoint from, const Arc& arc, SvgPoint to) {
  double rx = std::abs(arc.rx);
  double ry = std::abs(arc.ry);
  const double chord = std::hypot(to.x - from.x, to.y - from.y);
  const double size =
    std::max({std::abs(from.x), std::abs(from.y), std::abs(to.x), std::abs(to.y), rx, ry});
  // Ends that differ only by rounding would give an arbitrary arc, up to a whole ellipse.
  if (!(chord > 1e-9 * size) || !(rx > 0) || !(ry > 0)) {
    path.LineTo(to);
    return;
  }
  const double phi = std::fmod(arc.degrees, 360.0) * std::numbers::pi / 180;
  const double cos = std::cos(phi);
  const double sin = std::sin(phi);
  // Half of the way from `to` to `from`, along the axes of the ellipse.
  const double half_x = (from.x - to.x) / 2;
  const double half_y = (from.y - to.y) / 2;
  const double x = (cos * half_x) + (sin * half_y);
  const double y = (-sin * half_x) + (cos * half_y);
  // Radii that are far too small grow here first, so that dividing by them cannot overflow.
  const double largest = std::max(rx, ry);
  const double half = std::hypot(x, y);
  if (largest < half) {
    rx = rx / largest * half;
    ry = ry / largest * half;
    // The much smaller of two radii can end up as 0.
    if (rx == 0 || ry == 0) {
      path.LineTo(to);
      return;
    }
  }
  // The end in the space where the ellipse is the unit circle.
  double u = x / rx;
  double v = y / ry;
  double length = std::hypot(u, v);
  if (length > 1) {
    rx *= length;
    ry *= length;
    u /= length;
    v /= length;
    length = 1;
  }
  if (!(length > 0) || !std::isfinite(rx) || !std::isfinite(ry)) {
    path.LineTo(to);
    return;
  }
  const double factor = (arc.large != arc.sweep ? 1 : -1) *
                        std::sqrt(std::max(0.0, (1 - length) * (1 + length))) / length;
  const double cu = factor * v;
  const double cv = -factor * u;
  const double start = std::atan2(v - cv, u - cu);
  double sweep = std::atan2(-v - cv, -u - cu) - start;
  if (arc.sweep && sweep < 0) {
    sweep += 2 * std::numbers::pi;
  } else if (!arc.sweep && sweep > 0) {
    sweep -= 2 * std::numbers::pi;
  }
  const SvgPoint center{(cos * cu * rx) - (sin * cv * ry) + ((from.x + to.x) / 2),
                        (sin * cu * rx) + (cos * cv * ry) + ((from.y + to.y) / 2)};
  if (!std::isfinite(sweep) || !std::isfinite(center.x) || !std::isfinite(center.y)) {
    path.LineTo(to);
    return;
  }
  // Each cubic covers at most a quarter; the margin keeps an exact quarter in one.
  const int parts = std::clamp(
    static_cast<int>(std::ceil((std::abs(sweep) / (std::numbers::pi / 2)) - 1e-9)), 1, 4);
  const double step = sweep / parts;
  const double handle = 4.0 / 3 * std::tan(step / 4);
  const auto map = [&](double unit_x, double unit_y) {
    return SvgPoint{center.x + (cos * rx * unit_x) - (sin * ry * unit_y),
                    center.y + (sin * rx * unit_x) + (cos * ry * unit_y)};
  };
  for (int i = 0; i < parts; ++i) {
    const double a = start + (step * i);
    const double b = start + (step * (i + 1));
    path.CubicTo(map(std::cos(a) - (handle * std::sin(a)), std::sin(a) + (handle * std::cos(a))),
                 map(std::cos(b) + (handle * std::sin(b)), std::sin(b) - (handle * std::cos(b))),
                 i + 1 == parts ? to : map(std::cos(b), std::sin(b)));
    if (i + 1 < parts) {
      path.HideVertex();
    }
  }
}

bool TakeNumbers(std::string_view& text, std::span<double> numbers) {
  for (size_t i = 0; i < numbers.size(); ++i) {
    if (i > 0) {
      SkipSvgSeparator(text);
    }
    const std::optional<double> number = TakeSvgNumber(text);
    if (!number) {
      return false;
    }
    numbers[i] = *number;
  }
  return true;
}

// A flag of an arc is one digit, which needs nothing after it.
bool TakeFlag(std::string_view& text, bool& flag) {
  SkipSvgSeparator(text);
  if (!text.starts_with('0') && !text.starts_with('1')) {
    return false;
  }
  flag = text.front() == '1';
  text.remove_prefix(1);
  return true;
}

bool TakeArc(std::string_view& text, Arc& arc, std::span<double> end) {
  std::array<double, 3> numbers{};
  if (!TakeNumbers(text, numbers) || !TakeFlag(text, arc.large) || !TakeFlag(text, arc.sweep)) {
    return false;
  }
  arc.rx = numbers[0];
  arc.ry = numbers[1];
  arc.degrees = numbers[2];
  SkipSvgSeparator(text);
  return TakeNumbers(text, end);
}

class PathParser {
 public:
  explicit PathParser(std::string_view text) : text_(text) {}

  SvgPath Parse() {
    char command = 0;
    while (true) {
      SkipSvgSpace(text_);
      if (text_.empty()) {
        break;
      }
      if (std::string_view("MmLlHhVvCcSsQqTtAaZz").contains(text_.front())) {
        command = text_.front();
        text_.remove_prefix(1);
        SkipSvgSpace(text_);
      } else if (command == 0 || command == 'Z' || command == 'z') {
        break;
      } else {
        SkipSvgSeparator(text_);
      }
      if ((path_.empty() && command != 'M' && command != 'm') || !Segment(command)) {
        break;
      }
      // Further pairs after a move are lines.
      if (command == 'M') {
        command = 'L';
      } else if (command == 'm') {
        command = 'l';
      }
    }
    return std::move(path_);
  }

 private:
  // Takes the numbers of one segment and appends it. Appends nothing if one is missing.
  bool Segment(char command) {
    const bool relative = command >= 'a';
    const char kind = static_cast<char>(relative ? command - 'a' + 'A' : command);
    const SvgPoint origin = relative ? current_ : SvgPoint{};
    std::array<double, 6> n{};
    const auto point = [&](size_t i) { return Bounded(Add(origin, {n[i], n[i + 1]})); };
    // What S and T mirror is the current point, unless one of their family came before.
    SvgPoint cubic = current_;
    SvgPoint quadratic = current_;
    SvgPoint end = current_;
    switch (kind) {
      case 'M':
      case 'L':
        if (!TakeNumbers(text_, std::span(n).first(2))) {
          return false;
        }
        end = point(0);
        if (kind == 'M') {
          path_.MoveTo(end);
          start_ = end;
        } else {
          path_.LineTo(end);
        }
        break;
      case 'H':
      case 'V':
        if (!TakeNumbers(text_, std::span(n).first(1))) {
          return false;
        }
        if (kind == 'H') {
          end.x = Bounded(origin.x + n[0]);
        } else {
          end.y = Bounded(origin.y + n[0]);
        }
        path_.LineTo(end);
        break;
      case 'C':
        if (!TakeNumbers(text_, n)) {
          return false;
        }
        cubic = point(2);
        end = point(4);
        path_.CubicTo(point(0), cubic, end);
        break;
      case 'S': {
        if (!TakeNumbers(text_, std::span(n).first(4))) {
          return false;
        }
        const SvgPoint first = Toward(cubic_, current_, 2);
        cubic = point(0);
        end = point(2);
        path_.CubicTo(first, cubic, end);
        break;
      }
      case 'Q':
      case 'T':
        if (!TakeNumbers(text_, std::span(n).first(kind == 'Q' ? 4 : 2))) {
          return false;
        }
        quadratic = kind == 'Q' ? point(0) : Bounded(Toward(quadratic_, current_, 2));
        end = point(kind == 'Q' ? 2 : 0);
        path_.CubicTo(Toward(current_, quadratic, 2.0 / 3), Toward(end, quadratic, 2.0 / 3), end);
        break;
      case 'A': {
        Arc arc;
        if (!TakeArc(text_, arc, std::span(n).first(2))) {
          return false;
        }
        end = point(0);
        AppendArc(path_, current_, arc, end);
        break;
      }
      default:  // Z.
        path_.Close();
        end = start_;
        cubic = end;
        quadratic = end;
        break;
    }
    // After any other command, mirroring the new current point gives the point itself.
    cubic_ = kind == 'C' || kind == 'S' ? cubic : end;
    quadratic_ = kind == 'Q' || kind == 'T' ? quadratic : end;
    current_ = end;
    return true;
  }

  std::string_view text_;
  SvgPath path_;
  SvgPoint current_;
  SvgPoint start_;
  SvgPoint cubic_;      // The last control point, for S.
  SvgPoint quadratic_;  // The control point of the last quadratic, for T.
};

// Grows `low` and `high` to hold one coordinate of a cubic where it turns.
void AddExtremes(double p0, double p1, double p2, double p3, double& low, double& high) {
  // The derivative is 3 (a t^2 + b t + c).
  const double a = p3 - p0 + (3 * (p1 - p2));
  const double b = 2 * (p0 - (2 * p1) + p2);
  const double c = p1 - p0;
  const double discriminant = (b * b) - (4 * a * c);
  if (discriminant < 0) {
    return;
  }
  // The form that loses no precision when b^2 is much larger than a c.
  const double q = -(b + std::copysign(std::sqrt(discriminant), b)) / 2;
  for (const auto& [numerator, denominator] : {std::pair{q, a}, std::pair{c, q}}) {
    if (denominator == 0) {
      continue;
    }
    const double t = numerator / denominator;
    if (t > 0 && t < 1) {
      const double s = 1 - t;
      const double value =
        (s * s * s * p0) + (3 * s * s * t * p1) + (3 * s * t * t * p2) + (t * t * t * p3);
      low = std::min(low, value);
      high = std::max(high, value);
    }
  }
}

int LinesForCubic(SvgPoint p0, SvgPoint p1, SvgPoint p2, SvgPoint p3, double tolerance) {
  const double bend = std::max(std::hypot(p0.x - (2 * p1.x) + p2.x, p0.y - (2 * p1.y) + p2.y),
                               std::hypot(p1.x - (2 * p2.x) + p3.x, p1.y - (2 * p2.y) + p3.y));
  // The second derivative is at most 6 `bend`, and a chord over 1/n of the curve is at most an
  // eighth of that, divided by n^2, away from it.
  if (!(tolerance > 0)) {
    return kMaxLinesPerCurve;
  }
  const double squared = 0.75 * bend / tolerance;
  if (!(squared < kMaxLinesPerCurve * kMaxLinesPerCurve)) {
    return kMaxLinesPerCurve;
  }
  return std::max(1, static_cast<int>(std::ceil(std::sqrt(squared))));
}

void AddPoint(SvgContour& contour, SvgPoint point) {
  if (contour.points.empty() || contour.points.back() != point) {
    contour.points.push_back(point);
  }
}

}  // namespace

SvgPoint SvgMatrix::Map(SvgPoint point) const {
  return {(a * point.x) + (c * point.y) + e, (b * point.x) + (d * point.y) + f};
}

SvgMatrix SvgMatrix::Times(const SvgMatrix& inner) const {
  return {.a = (a * inner.a) + (c * inner.b),
          .b = (b * inner.a) + (d * inner.b),
          .c = (a * inner.c) + (c * inner.d),
          .d = (b * inner.c) + (d * inner.d),
          .e = (a * inner.e) + (c * inner.f) + e,
          .f = (b * inner.e) + (d * inner.f) + f};
}

std::optional<SvgMatrix> SvgMatrix::Inverse() const {
  const double determinant = (a * d) - (b * c);
  if (!std::isfinite(determinant) || determinant == 0) {
    return std::nullopt;
  }
  const SvgMatrix inverse{.a = d / determinant,
                          .b = -b / determinant,
                          .c = -c / determinant,
                          .d = a / determinant,
                          .e = ((c * f) - (d * e)) / determinant,
                          .f = ((b * e) - (a * f)) / determinant};
  for (const double number : {inverse.a, inverse.b, inverse.c, inverse.d, inverse.e, inverse.f}) {
    if (!std::isfinite(number)) {
      return std::nullopt;
    }
  }
  return inverse;
}

SvgRect MapRect(const SvgMatrix& matrix, const SvgRect& rect) {
  const std::array corners{matrix.Map({rect.left, rect.top}), matrix.Map({rect.right, rect.top}),
                           matrix.Map({rect.right, rect.bottom}),
                           matrix.Map({rect.left, rect.bottom})};
  constexpr double kMax = std::numeric_limits<double>::max();
  SvgRect mapped{.left = kMax, .top = kMax, .right = -kMax, .bottom = -kMax};
  for (const SvgPoint corner : corners) {
    const double x = Bounded(corner.x, kMax);
    const double y = Bounded(corner.y, kMax);
    mapped.left = std::min(mapped.left, x);
    mapped.top = std::min(mapped.top, y);
    mapped.right = std::max(mapped.right, x);
    mapped.bottom = std::max(mapped.bottom, y);
  }
  return mapped;
}

SvgPath SvgPath::Parse(std::string_view d) { return PathParser(d).Parse(); }

SvgPath SvgPath::Rect(double x, double y, double width, double height, double rx, double ry) {
  SvgPath path;
  if (!(width > 0) || !(height > 0)) {
    return path;
  }
  rx = std::min(rx, width / 2);
  ry = std::min(ry, height / 2);
  const double right = x + width;
  const double bottom = y + height;
  if (!(rx > 0) || !(ry > 0)) {
    path.MoveTo({x, y});
    path.LineTo({right, y});
    path.LineTo({right, bottom});
    path.LineTo({x, bottom});
    path.Close();
    return path;
  }
  // From a corner of the box to the control points of the rounded corner next to it.
  const double hx = rx * (1 - kQuarterHandle);
  const double hy = ry * (1 - kQuarterHandle);
  path.MoveTo({x + rx, y});
  path.LineTo({right - rx, y});
  path.CubicTo({right - hx, y}, {right, y + hy}, {right, y + ry});
  path.LineTo({right, bottom - ry});
  path.CubicTo({right, bottom - hy}, {right - hx, bottom}, {right - rx, bottom});
  path.LineTo({x + rx, bottom});
  path.CubicTo({x + hx, bottom}, {x, bottom - hy}, {x, bottom - ry});
  path.LineTo({x, y + ry});
  path.CubicTo({x, y + hy}, {x + hx, y}, {x + rx, y});
  path.Close();
  return path;
}

SvgPath SvgPath::Ellipse(double cx, double cy, double rx, double ry) {
  SvgPath path;
  if (!(rx > 0) || !(ry > 0)) {
    return path;
  }
  const double hx = rx * kQuarterHandle;
  const double hy = ry * kQuarterHandle;
  path.MoveTo({cx + rx, cy});
  path.CubicTo({cx + rx, cy + hy}, {cx + hx, cy + ry}, {cx, cy + ry});
  path.CubicTo({cx - hx, cy + ry}, {cx - rx, cy + hy}, {cx - rx, cy});
  path.CubicTo({cx - rx, cy - hy}, {cx - hx, cy - ry}, {cx, cy - ry});
  path.CubicTo({cx + hx, cy - ry}, {cx + rx, cy - hy}, {cx + rx, cy});
  path.Close();
  return path;
}

void SvgPath::MoveTo(SvgPoint to) {
  start_ = points_.size();
  verbs_.push_back(Verb::kMove);
  points_.push_back(Bounded(to));
}

bool SvgPath::Continue() {
  if (verbs_.empty()) {
    return false;
  }
  if (verbs_.back() == Verb::kClose) {
    MoveTo(SvgPoint{points_[start_]});
  }
  return true;
}

void SvgPath::LineTo(SvgPoint to) {
  if (Continue()) {
    verbs_.push_back(Verb::kLine);
    points_.push_back(Bounded(to));
  }
}

void SvgPath::CubicTo(SvgPoint control1, SvgPoint control2, SvgPoint to) {
  if (Continue()) {
    verbs_.push_back(Verb::kCubic);
    points_.push_back(Bounded(control1));
    points_.push_back(Bounded(control2));
    points_.push_back(Bounded(to));
  }
}

void SvgPath::Close() {
  if (!verbs_.empty() && verbs_.back() != Verb::kClose) {
    verbs_.push_back(Verb::kClose);
  }
}

std::optional<SvgRect> SvgPath::Bounds() const {
  SvgRect bounds{.left = kMaxCoordinate,
                 .top = kMaxCoordinate,
                 .right = -kMaxCoordinate,
                 .bottom = -kMaxCoordinate};
  bool any = false;
  const auto add = [&](SvgPoint point) {
    any = true;
    bounds.left = std::min(bounds.left, point.x);
    bounds.top = std::min(bounds.top, point.y);
    bounds.right = std::max(bounds.right, point.x);
    bounds.bottom = std::max(bounds.bottom, point.y);
  };
  size_t next = 0;
  for (const Verb verb : verbs_) {
    switch (verb) {
      case Verb::kMove:
        // A move that nothing follows is not part of any curve.
        ++next;
        break;
      case Verb::kLine:
        add(points_[next - 1]);
        add(points_[next]);
        ++next;
        break;
      case Verb::kCubic: {
        const SvgPoint p0 = points_[next - 1];
        const SvgPoint p1 = points_[next];
        const SvgPoint p2 = points_[next + 1];
        const SvgPoint p3 = points_[next + 2];
        add(p0);
        add(p3);
        AddExtremes(p0.x, p1.x, p2.x, p3.x, bounds.left, bounds.right);
        AddExtremes(p0.y, p1.y, p2.y, p3.y, bounds.top, bounds.bottom);
        next += 3;
        break;
      }
      case Verb::kClose:
        add(points_[next - 1]);
        break;
    }
  }
  return any ? std::optional(bounds) : std::nullopt;
}

double SvgVertex::Angle() const {
  const SvgPoint none;
  if (in == none || out == none) {
    const SvgPoint only = in == none ? out : in;
    return std::atan2(only.y, only.x);
  }
  double from = std::atan2(in.y, in.x);
  const double to = std::atan2(out.y, out.x);
  // The smaller of the two turns between them.
  if (std::abs(to - from) > std::numbers::pi) {
    from += from < to ? 2 * std::numbers::pi : -2 * std::numbers::pi;
  }
  return (from + to) / 2;
}

std::vector<SvgVertex> SvgPathVertices(const SvgPath& path, bool between) {
  // Returns the way from the first point to the first of the others that is not at the same place.
  const auto direction = [](SvgPoint from, std::initializer_list<SvgPoint> others) {
    for (const SvgPoint to : others) {
      if (to != from) {
        return SvgPoint{to.x - from.x, to.y - from.y};
      }
    }
    return SvgPoint{};
  };
  const std::vector<SvgPoint>& points = path.points();
  std::vector<SvgVertex> vertices;
  vertices.reserve(between ? path.verbs().size() : 4);
  size_t start = 0;  // The vertex where the contour began.
  size_t next = 0;   // In `points`.
  auto hidden = path.hidden().begin();
  bool divided = false;  // Whether the last vertex only divides a curve, so moves on with it.
  bool closed = false;
  // Adds a segment that leaves the last vertex by `out`. One of no length goes on as before.
  const auto add = [&](SvgPoint to, SvgPoint out, SvgPoint in) {
    SvgVertex& last = vertices.back();
    if (out == SvgPoint{}) {
      out = in = last.in;
    } else {
      // Nothing went on before the segments of no length at the start, so they go where this does.
      for (size_t i = vertices.size() - 1; i > start && vertices[i].in == SvgPoint{}; --i) {
        vertices[i].in = out;
        vertices[i - 1].out = out;
      }
    }
    if (divided) {
      last.point = to;
      last.in = in;
    } else {
      last.out = out;
      // The start of the contour is still needed to close it.
      if (!between && vertices.size() - 1 > start) {
        vertices.pop_back();
      }
      vertices.push_back({.point = to, .in = in});
    }
  };
  for (const SvgPath::Verb verb : path.verbs()) {
    switch (verb) {
      case SvgPath::Verb::kMove:
        // What goes on after a Z does so from the vertex that is there.
        if (!closed || points[next] != vertices.back().point) {
          if (!between && vertices.size() > 1) {
            vertices.resize(1);
          }
          vertices.push_back({.point = points[next]});
        } else if (!between && vertices.size() > 2) {
          vertices[1] = vertices.back();
          vertices.resize(2);
        }
        start = vertices.size() - 1;
        next += 1;
        break;
      case SvgPath::Verb::kLine: {
        const SvgPoint way = direction(vertices.back().point, {points[next]});
        add(points[next], way, way);
        next += 1;
        break;
      }
      case SvgPath::Verb::kCubic: {
        const SvgPoint from = vertices.back().point;
        const SvgPoint end = points[next + 2];
        const SvgPoint back = direction(end, {points[next + 1], points[next], from});
        add(end, direction(from, {points[next], points[next + 1], end}), {-back.x, -back.y});
        divided = hidden != path.hidden().end() && *hidden == next + 2;
        hidden += divided ? 1 : 0;
        next += 3;
        break;
      }
      case SvgPath::Verb::kClose: {
        const SvgPoint way = direction(vertices.back().point, {vertices[start].point});
        add(vertices[start].point, way, way);
        vertices.back().out = vertices[start].out;
        vertices[start].in = vertices.back().in;
        break;
      }
    }
    closed = verb == SvgPath::Verb::kClose;
  }
  return vertices;
}

std::optional<std::vector<SvgContour>> FlattenSvgPath(const SvgPath& path, const SvgMatrix& matrix,
                                                      double tolerance, size_t max_points) {
  std::vector<SvgContour> contours;
  size_t count = 0;  // The points in `contours`.
  SvgContour contour;
  bool drawn = false;  // Whether the contour has more than its move.
  const auto finish = [&] {
    if (drawn) {
      if (contour.closed && contour.points.size() > 1 &&
          contour.points.back() == contour.points.front()) {
        contour.points.pop_back();
      }
      count += contour.points.size();
      contours.push_back(std::move(contour));
    }
    contour = {};
    drawn = false;
  };
  const std::vector<SvgPoint>& points = path.points();
  size_t next = 0;
  SvgPoint current;
  const auto take = [&] { return Bounded(matrix.Map(points[next++])); };
  for (const SvgPath::Verb verb : path.verbs()) {
    // A verb adds at most the lines of one curve.
    if (count + contour.points.size() > max_points) {
      return std::nullopt;
    }
    switch (verb) {
      case SvgPath::Verb::kMove:
        finish();
        current = take();
        AddPoint(contour, current);
        break;
      case SvgPath::Verb::kLine:
        current = take();
        AddPoint(contour, current);
        drawn = true;
        break;
      case SvgPath::Verb::kCubic: {
        const SvgPoint p1 = take();
        const SvgPoint p2 = take();
        const SvgPoint p3 = take();
        const int lines = LinesForCubic(current, p1, p2, p3, tolerance);
        for (int i = 1; i < lines; ++i) {
          const double t = static_cast<double>(i) / lines;
          const SvgPoint a = Toward(current, p1, t);
          const SvgPoint b = Toward(p1, p2, t);
          const SvgPoint c = Toward(p2, p3, t);
          AddPoint(contour, Toward(Toward(a, b, t), Toward(b, c, t), t));
        }
        AddPoint(contour, p3);
        current = p3;
        drawn = true;
        break;
      }
      case SvgPath::Verb::kClose:
        contour.closed = true;
        drawn = true;
        break;
    }
  }
  finish();
  if (count > max_points) {
    return std::nullopt;
  }
  return contours;
}

}  // namespace mimikit
