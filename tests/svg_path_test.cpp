#include "image/svg_path.hpp"

#include <cmath>
#include <numbers>
#include <string_view>
#include <vector>

#include <doctest/doctest.h>

namespace mimikit {
namespace {

using Verb = SvgPath::Verb;
using Verbs = std::vector<Verb>;
using Points = std::vector<SvgPoint>;

constexpr Verb kMove = Verb::kMove;
constexpr Verb kLine = Verb::kLine;
constexpr Verb kCubic = Verb::kCubic;
constexpr Verb kClose = Verb::kClose;

void CheckBounds(const SvgPath& path, SvgRect expected, double epsilon = 1e-9) {
  REQUIRE(path.Bounds().has_value());
  const SvgRect bounds = *path.Bounds();
  CHECK(std::abs(bounds.left - expected.left) <= epsilon);
  CHECK(std::abs(bounds.top - expected.top) <= epsilon);
  CHECK(std::abs(bounds.right - expected.right) <= epsilon);
  CHECK(std::abs(bounds.bottom - expected.bottom) <= epsilon);
}

TEST_CASE("Path numbers need no separators") {
  const SvgPath path = SvgPath::Parse("M0 0-1-.5.5,1");
  CHECK(path.verbs() == Verbs{kMove, kLine, kLine});
  CHECK(path.points() == Points{{0, 0}, {-1, -0.5}, {0.5, 1}});
}

TEST_CASE("Path commands, absolute and relative") {
  const SvgPath path = SvgPath::Parse("m1 1 2 0h3v4H0V0zl1 0");
  CHECK(path.verbs() == Verbs{kMove, kLine, kLine, kLine, kLine, kLine, kClose, kMove, kLine});
  CHECK(path.points() == Points{{1, 1}, {3, 1}, {6, 1}, {6, 5}, {0, 5}, {0, 0}, {1, 1}, {2, 1}});
}

TEST_CASE("Path keeps what comes before the first mistake") {
  for (const std::string_view d : {"M1 2L3 4 5", "M1 2L3 4,L5 6", "M1 2L3 4X", "M1 2L3 4,"}) {
    CHECK(SvgPath::Parse(d).points() == Points{{1, 2}, {3, 4}});
  }
  CHECK(SvgPath::Parse("L1 2").empty());
  CHECK(SvgPath::Parse("1 2").empty());
  CHECK(SvgPath::Parse("").empty());
  CHECK(SvgPath::Parse("M1 2z3 4").verbs() == Verbs{kMove, kClose});
}

TEST_CASE("Smooth curves mirror only their own family") {
  const SvgPath cubic = SvgPath::Parse("M0 0C0 1 2 3 4 4S8 9 10 10");
  CHECK(cubic.points()[4] == SvgPoint{6, 5});
  const SvgPath after_line = SvgPath::Parse("M0 0L4 4S8 9 10 10");
  CHECK(after_line.points()[2] == SvgPoint{4, 4});
  // A quadratic with its control point at (3, 3), then its mirror at (9, -3).
  const SvgPath quadratic = SvgPath::Parse("M0 0Q3 3 6 0T12 0");
  CHECK(quadratic.points()[1] == SvgPoint{2, 2});
  CHECK(quadratic.points()[4] == SvgPoint{8, -2});
  const SvgPath after_cubic = SvgPath::Parse("M0 0C0 1 2 3 6 0T12 0");
  CHECK(after_cubic.points()[4] == SvgPoint{6, 0});
}

TEST_CASE("Arc flags need no separators") {
  const SvgPath glued = SvgPath::Parse("M0 0a5 5 0 0141 36");
  const SvgPath spaced = SvgPath::Parse("M0 0a5 5 0 0 1 41 36");
  CHECK(glued.points() == spaced.points());
  CHECK(glued.points().back() == SvgPoint{41, 36});
}

TEST_CASE("Arcs make a circle") {
  const SvgPath path = SvgPath::Parse("M10 0A10 10 0 0 1 -10 0A10 10 0 0 1 10 0");
  CHECK(path.verbs() == Verbs{kMove, kCubic, kCubic, kCubic, kCubic});
  CheckBounds(path, {-10, -10, 10, 10}, 0.01);
  // The large arc goes the long way around.
  CheckBounds(SvgPath::Parse("M10 0A10 10 0 1 0 0 10"), {-10, -10, 10, 10}, 0.01);
}

TEST_CASE("Arcs that end where they start are lines") {
  const SvgPath path = SvgPath::Parse("M36 36A5 5 0 0 1 41.2 36.2A5 5 0 0 1 41.2 36.2");
  CHECK(path.verbs().back() == kLine);
  const SvgPath almost = SvgPath::Parse("M1e6 0A5 5 0 1 1 1000000.0000001 0");
  CHECK(almost.verbs() == Verbs{kMove, kLine});
}

TEST_CASE("Arcs with extreme radii") {
  CHECK(SvgPath::Parse("M0 0A0 5 0 0 1 10 0").verbs() == Verbs{kMove, kLine});
  CHECK(SvgPath::Parse("M0 0A1e300 1e300 0 0 1 10 0").verbs() == Verbs{kMove, kLine});
  // Too small radii grow to half of the way.
  CheckBounds(SvgPath::Parse("M0 0A1e-320 1e-320 0 0 1 10 0"), {0, -5, 10, 0}, 0.01);
  CHECK(SvgPath::Parse("M0 0A1e-320 1 0 0 1 10 0").points().back() == SvgPoint{10, 0});
  // The smaller radius ends up as 0 when both grow.
  CHECK(SvgPath::Parse("M0 0A5e-324 1 0 0 1 1e9 0").verbs() == Verbs{kMove, kLine});
  CHECK(SvgPath::Parse("M0 0A5 5 1e308 0 1 10 0").points().back() == SvgPoint{10, 0});
}

TEST_CASE("Numbers are clamped") {
  const SvgPath path = SvgPath::Parse("M1e300 -1e300l1e308 1e308");
  for (const SvgPoint point : path.points()) {
    CHECK(std::abs(point.x) <= SvgPath::kMaxCoordinate);
    CHECK(std::abs(point.y) <= SvgPath::kMaxCoordinate);
  }
}

TEST_CASE("Bounds are of the curves") {
  CheckBounds(SvgPath::Parse("M0 0C0 4 8 4 8 0"), {0, 0, 8, 3});
  CheckBounds(SvgPath::Parse("M0 0Q5 10 10 0"), {0, 0, 10, 5});
  CheckBounds(SvgPath::Parse("M1 1h1M100 100"), {1, 1, 2, 1});
  CHECK_FALSE(SvgPath::Parse("M5 5").Bounds().has_value());
  CheckBounds(SvgPath::Parse("M5 5z"), {5, 5, 5, 5});
}

TEST_CASE("Rectangles and ellipses") {
  CheckBounds(SvgPath::Rect(1, 2, 10, 20, 100, 3), {1, 2, 11, 22});
  CHECK(SvgPath::Rect(1, 2, 10, 20, 0, 3).verbs() == Verbs{kMove, kLine, kLine, kLine, kClose});
  CHECK(SvgPath::Rect(0, 0, 0, 1, 0, 0).empty());
  const SvgPath ellipse = SvgPath::Ellipse(1, 2, 3, 4);
  CHECK(ellipse.points()[0] == SvgPoint{4, 2});
  CHECK(ellipse.points()[3] == SvgPoint{1, 6});  // Clockwise.
  CheckBounds(ellipse, {-2, -2, 4, 6});
  CHECK(SvgPath::Ellipse(0, 0, -1, 1).empty());
}

TEST_CASE("Flattening keeps within the tolerance") {
  const SvgPath circle = SvgPath::Ellipse(0, 0, 100, 100);
  for (const double tolerance : {1.0, 0.1, 0.01}) {
    const std::vector<SvgContour> contours = *FlattenSvgPath(circle, {}, tolerance);
    REQUIRE(contours.size() == 1);
    CHECK(contours[0].closed);
    const Points& points = contours[0].points;
    for (size_t i = 0; i < points.size(); ++i) {
      const SvgPoint a = points[i];
      const SvgPoint b = points[(i + 1) % points.size()];
      // The cubic itself is off the circle by up to 0.03.
      CHECK(std::hypot((a.x + b.x) / 2, (a.y + b.y) / 2) >= 100 - tolerance - 0.03);
    }
  }
  CHECK(FlattenSvgPath(circle, {}, 0)->front().points.size() <= 4 * 256);
}

TEST_CASE("Flattening gives up on too many points") {
  const SvgPath circle = SvgPath::Ellipse(0, 0, 100, 100);
  const size_t points = FlattenSvgPath(circle, {}, 0.1)->front().points.size();
  CHECK(FlattenSvgPath(circle, {}, 0.1, points + 1).has_value());
  CHECK(!FlattenSvgPath(circle, {}, 0.1, points - 1).has_value());
  CHECK(!FlattenSvgPath(SvgPath::Parse("M0 0h1M0 0h1"), {}, 0.1, 3).has_value());
}

TEST_CASE("Flattening drops moves but keeps dots") {
  CHECK(FlattenSvgPath(SvgPath::Parse("M5 5"), {}, 0.1)->empty());
  for (const std::string_view d : {"M5 5h0", "M5 5z", "M1 1M5 5l0 0M9 9"}) {
    const std::vector<SvgContour> contours = *FlattenSvgPath(SvgPath::Parse(d), {}, 0.1);
    REQUIRE(contours.size() == 1);
    CHECK(contours[0].points == Points{{5, 5}});
  }
  const std::vector<SvgContour> mapped =
    *FlattenSvgPath(SvgPath::Parse("M1 1h1"), {.a = 1e300, .d = 1e300}, 0.1);
  CHECK(mapped[0].points == Points{{1e9, 1e9}});
}

TEST_CASE("The first and the last vertex do not need those between") {
  for (const std::string_view d :
       {"M1 1h1", "M1 1h1v1h1v1", "M1 1h1v1z", "M1 1h1v1zh5v1", "M1 1h1v1zM4 4h1v1z", "M1 1M2 2",
        "M1 1a4 4 0 1 1 8 0a4 4 0 1 1 -8 0z", "M1 1h1v1M5 5h1v1h1zm1 1", "M1 1h0v2",
        "M1 1h1zh1zh1zh1zh1", "M1 1v1zh1zh1zv1z"}) {
    CAPTURE(d);
    const SvgPath path = SvgPath::Parse(d);
    const std::vector<SvgVertex> all = SvgPathVertices(path, true);
    const std::vector<SvgVertex> ends = SvgPathVertices(path, false);
    CHECK(all.size() <= path.verbs().size());
    CHECK(ends.size() <= 4);
    CHECK(ends.front().point == all.front().point);
    CHECK(ends.front().Angle() == all.front().Angle());
    CHECK(ends.back().point == all.back().point);
    CHECK(ends.back().Angle() == all.back().Angle());
  }
}

TEST_CASE("A vertex before segments of no length points where the path goes on") {
  for (const bool between : {true, false}) {
    const SvgPath path = SvgPath::Parse("M1 1L1 1L1 1L1 5");
    for (const SvgVertex& vertex : SvgPathVertices(path, between)) {
      CHECK(vertex.Angle() == doctest::Approx(std::numbers::pi / 2));
    }
  }
}

TEST_CASE("Matrices") {
  const SvgMatrix scale{.a = 2, .d = 3};
  const SvgMatrix move{.e = 1, .f = 1};
  CHECK(scale.Times(move).Map({1, 1}) == SvgPoint{4, 6});
  CHECK(scale.Inverse()->Map({2, 3}) == SvgPoint{1, 1});
  CHECK(!SvgMatrix{.a = 0}.Inverse());
  const SvgRect mapped = MapRect({.a = -1}, {0, 0, 2, 1});
  CHECK(mapped.left == -2);
  CHECK(mapped.right == 0);
}

}  // namespace
}  // namespace mimikit
