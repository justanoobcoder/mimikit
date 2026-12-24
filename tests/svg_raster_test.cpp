#include "image/svg_raster.hpp"

#include <cmath>
#include <cstdint>
#include <numbers>
#include <string_view>
#include <vector>

#include <doctest/doctest.h>

#include "image/svg_path.hpp"

namespace mimikit {
namespace {

constexpr SvgPixelRect kClip{-100, -100, 300, 300};

std::vector<SvgContour> Flatten(std::string_view d) {
  return *FlattenSvgPath(SvgPath::Parse(d), {}, 0.01);
}

SvgCoverage Fill(std::string_view d, SvgFillRule rule = SvgFillRule::kNonZero,
                 const SvgPixelRect& clip = kClip) {
  return FillSvgContours(Flatten(d), rule, clip);
}

SvgCoverage Stroke(std::string_view d, const SvgStroke& stroke) {
  const auto outline = StrokeSvgContours(Flatten(d), stroke, 0.01);
  REQUIRE(outline.has_value());
  return FillSvgContours(*outline, SvgFillRule::kNonZero, kClip);
}

// Returns how much of the pixel at (x, y) is covered, up to 255.
int At(const SvgCoverage& coverage, int x, int y) {
  const SvgPixelRect& area = coverage.area;
  if (x < area.left || x >= area.right || y < area.top || y >= area.bottom) {
    return 0;
  }
  return coverage.values[(static_cast<size_t>(y - area.top) * static_cast<size_t>(area.width())) +
                         static_cast<size_t>(x - area.left)];
}

double Area(const SvgCoverage& coverage) {
  double sum = 0;
  for (const uint8_t value : coverage.values) {
    sum += value;
  }
  return sum / 255;
}

void CheckArea(const SvgCoverage& coverage, double expected, double relative = 0.005) {
  CHECK(std::abs(Area(coverage) - expected) <= (expected * relative) + 0.01);
}

TEST_CASE("Rectangles at fractions of pixels") {
  const SvgCoverage coverage = Fill("M.25 0H3.5V2H.25Z");
  CHECK(coverage.area.width() == 4);
  CHECK(coverage.area.height() == 2);
  CHECK(coverage.values == std::vector<uint8_t>{191, 255, 255, 128, 191, 255, 255, 128});
  CHECK(Fill("M0 .25h1v1h-1z").values == std::vector<uint8_t>{191, 64});
}

TEST_CASE("Nothing is left beside a shape") {
  const SvgCoverage coverage = FillSvgContours(
    Flatten("M.1 .3L97.7 13.9L55.3 88.1ZM200 0h1v100h-1z"), SvgFillRule::kNonZero, kClip);
  CHECK(At(coverage, 50, 30) == 255);
  for (int y = 0; y < 100; ++y) {
    for (int x = 99; x < 200; ++x) {
      REQUIRE(At(coverage, x, y) == 0);
    }
  }
}

TEST_CASE("Fill rules") {
  constexpr std::string_view kNested = "M0 0h10v10h-10zM2 2h6v6h-6z";
  CheckArea(Fill(kNested), 100);
  CheckArea(Fill(kNested, SvgFillRule::kEvenOdd), 64);
  constexpr std::string_view kThrice = "M0 0h4v4h-4zM0 0h4v4h-4zM0 0h4v4h-4z";
  CheckArea(Fill(kThrice), 16);
  CheckArea(Fill(kThrice, SvgFillRule::kEvenOdd), 16);
}

TEST_CASE("Clipping on each side") {
  constexpr SvgPixelRect kSmall{0, 0, 8, 8};
  for (const std::string_view d :
       {"M-5 2H4V6H-5Z", "M4 2H20V6H4Z", "M2 -5H6V4H2Z", "M2 4H6V20H2Z"}) {
    CheckArea(Fill(d, SvgFillRule::kNonZero, kSmall), 16);
  }
  // A slope that leaves through both sides.
  CheckArea(Fill("M-8 0L16 8H-8Z", SvgFillRule::kNonZero, kSmall), 8 * 4);
  CHECK(Fill("M9 0h5v5h-5z", SvgFillRule::kNonZero, kSmall).values.empty());
  CHECK(Fill("M0 0h5v5h-5z", SvgFillRule::kNonZero, {}).values.empty());
}

TEST_CASE("Far away coordinates") {
  constexpr SvgPixelRect kSmall{0, 0, 16, 16};
  CheckArea(Fill("M-1e9 -1e9H1e9V1e9H-1e9Z", SvgFillRule::kNonZero, kSmall), 256);
  CheckArea(Fill("M-1e9 -1e9L1e9 1e9H-1e9Z", SvgFillRule::kNonZero, kSmall), 128);
}

TEST_CASE("Area of a circle") {
  const std::vector<SvgContour> circle =
    *FlattenSvgPath(SvgPath::Ellipse(30.3, 30.7, 20, 20), {}, 0.1);
  CheckArea(FillSvgContours(circle, SvgFillRule::kNonZero, kClip), std::numbers::pi * 400);
}

TEST_CASE("Caps") {
  constexpr std::string_view kLine = "M10 10h20";
  CheckArea(Stroke(kLine, {.width = 4}), 80);
  const SvgCoverage square = Stroke(kLine, {.width = 4, .cap = SvgCap::kSquare});
  CheckArea(square, 96);
  CHECK(square.area.left == 8);
  CHECK(square.area.right == 32);
  CheckArea(Stroke(kLine, {.width = 4, .cap = SvgCap::kRound}), 80 + (std::numbers::pi * 4), 0.01);
}

TEST_CASE("Dots of zero-length paths") {
  for (const std::string_view d : {"M5 5h0", "M5 5z"}) {
    CheckArea(Stroke(d, {.width = 4, .cap = SvgCap::kRound}), std::numbers::pi * 4, 0.02);
    CheckArea(Stroke(d, {.width = 4, .cap = SvgCap::kSquare}), 16);
    CHECK(Stroke(d, {.width = 4}).values.empty());
  }
  CHECK(Stroke("M5 5", {.width = 4, .cap = SvgCap::kRound}).values.empty());
}

TEST_CASE("Joins of a square") {
  constexpr std::string_view kSquare = "M10 10h20v20h-20z";
  // The ring of a 20 pixel square stroked 4 wide, without its corners.
  CheckArea(Stroke(kSquare, {.width = 4}), (24 * 24) - (16 * 16));
  CheckArea(Stroke(kSquare, {.width = 4, .join = SvgJoin::kBevel}), 320 - 8);
  CheckArea(Stroke(kSquare, {.width = 4, .join = SvgJoin::kRound}), 304 + (std::numbers::pi * 4));
  // A right angle has a miter of 1.414 widths.
  CheckArea(Stroke(kSquare, {.width = 4, .miter_limit = 1.4}), 312);
  // The other direction around.
  CheckArea(Stroke("M10 10v20h20v-20z", {.width = 4}), 320);
  // Wider than the square is: no hole.
  CheckArea(Stroke(kSquare, {.width = 50}), 70 * 70);
}

TEST_CASE("The inner side of a corner is covered once") {
  // The corner is at (10.5, 10.5), so the edges go through the middles of pixels.
  const SvgCoverage coverage = Stroke("M2 10.5H10.5V2", {.width = 4});
  // Three quarters of the pixel, as it is not counted by both segments.
  CHECK(At(coverage, 8, 8) == 191);
}

TEST_CASE("Miter limit at a sharp turn") {
  constexpr std::string_view kSpike = "M0 20L40 24L0 28";
  CHECK(Stroke(kSpike, {.width = 2, .miter_limit = 20}).area.right > 48);
  CHECK(Stroke(kSpike, {.width = 2}).area.right <= 41);
}

TEST_CASE("Turning back and going straight on") {
  CheckArea(Stroke("M0 0H10H20", {.width = 2}), 40);
  CheckArea(Stroke("M0 0H20H10", {.width = 2}), 40);
  CheckArea(Stroke("M0 4H20H10", {.width = 8, .join = SvgJoin::kRound}),
            160 + (std::numbers::pi * 8), 0.01);
  CheckArea(Stroke("M0 0H20z", {.width = 2}), 40);
}

TEST_CASE("Ring of a circle") {
  for (const SvgJoin join : {SvgJoin::kMiter, SvgJoin::kRound, SvgJoin::kBevel}) {
    const auto outline =
      StrokeSvgContours(*FlattenSvgPath(SvgPath::Ellipse(50, 50, 30, 30), {}, 0.05),
                        {.width = 6, .join = join}, 0.05);
    REQUIRE(outline.has_value());
    const SvgCoverage ring = FillSvgContours(*outline, SvgFillRule::kNonZero, kClip);
    CheckArea(ring, std::numbers::pi * ((33 * 33) - (27 * 27)));
    CHECK(At(ring, 50, 50) == 0);
    CHECK(At(ring, 80, 50) == 255);
  }
}

TEST_CASE("Dashes") {
  constexpr std::string_view kLine = "M0 1h20";
  const auto area = [&](std::vector<double> dashes, double offset = 0) {
    return Area(Stroke(kLine, {.width = 2, .dashes = std::move(dashes), .dash_offset = offset}));
  };
  CHECK(area({4, 4}) == doctest::Approx(24));
  CHECK(area({4, 4}, 4) == doctest::Approx(16));
  CHECK(area({4, 4}, -4) == doctest::Approx(16));
  CHECK(area({4, 4}, 2) == doctest::Approx(20));
  // An odd count repeats: 2 on, 2 off.
  CHECK(area({2}) == doctest::Approx(20));
  CHECK(area({0, 0}) == doctest::Approx(40));
  CHECK(area({5, 5}) == doctest::Approx(20));
  // The phase is kept around corners, and starts anew for each contour.
  CHECK(Stroke("M0 0h6v6", {.width = 2, .dashes = {4, 4}}).area.bottom == 6);
  CheckArea(Stroke("M0 1h6M0 5h6", {.width = 2, .dashes = {4, 4}}), 16);
}

TEST_CASE("Dashes of no length are dots") {
  const SvgStroke stroke{.width = 4, .cap = SvgCap::kRound, .dashes = {0, 10}};
  CheckArea(Stroke("M10 10h25", stroke), 3 * std::numbers::pi * 4, 0.02);
  CHECK(Stroke("M10 10h25", {.width = 4, .dashes = {0, 10}}).values.empty());
  // A square dot turns with the path.
  const SvgCoverage diamond =
    Stroke("M10 10l20 20", {.width = 4, .cap = SvgCap::kSquare, .dashes = {0, 100}});
  CHECK(diamond.area.left == 7);
  // No dot where the path ends just as a dash would begin.
  CheckArea(Stroke("M10 10h10", {.width = 4, .cap = SvgCap::kRound, .dashes = {5, 5}}),
            20 + (std::numbers::pi * 4), 0.02);
}

TEST_CASE("A closed path joins the dash at its end to that at its start") {
  // The dash goes around the corner at the start, which is then a miter.
  const SvgCoverage joined =
    Stroke("M10 10h20v20h-20z", {.width = 4, .dashes = {10, 10}, .dash_offset = 5});
  CHECK(At(joined, 8, 8) == 255);
  const SvgCoverage whole = Stroke("M10 10h20v20h-20z", {.width = 4, .dashes = {100, 1}});
  CheckArea(whole, 320);
  const SvgCoverage apart = Stroke("M10 10h20v20h-20z", {.width = 4, .dashes = {10, 10}});
  CHECK(At(apart, 8, 8) == 0);
}

TEST_CASE("Too many dashes make a solid line") {
  CheckArea(Stroke("M0 1h20", {.width = 2, .dashes = {1e-300, 1e-300}}), 40);
  CheckArea(Stroke("M0 1h20", {.width = 2, .dashes = {1e-5, 1e-5}}), 40);
  const std::vector<SvgContour> huge = {{.points = {{-1e9, 1}, {1e9, 1}}}};
  const auto outline = StrokeSvgContours(huge, {.width = 2, .dashes = {1, 1}}, 0.1);
  REQUIRE(outline.has_value());
  CHECK(outline->size() == 1);
}

TEST_CASE("Too large an outline is not made") {
  SvgContour zigzag;
  for (int i = 0; i < 1'000'000; ++i) {
    zigzag.points.push_back({i * 1.0, (i % 2) * 10.0});
  }
  const std::vector<SvgContour> contours = {zigzag};
  CHECK(!StrokeSvgContours(contours, {.width = 2}, 0.1));
}

TEST_CASE("Strokes without width or with extreme numbers") {
  const std::vector<SvgContour> line = Flatten("M0 0h10v10");
  CHECK(StrokeSvgContours(line, {.width = 0}, 0.1)->empty());
  CHECK(StrokeSvgContours(line, {.width = 5e-324}, 0.1)->empty());
  for (const SvgStroke& stroke :
       {SvgStroke{.width = 1e300, .join = SvgJoin::kRound},
        SvgStroke{.width = 1e300, .miter_limit = 1e300}, SvgStroke{.width = 1e-300}}) {
    const auto outline = StrokeSvgContours(line, stroke, 0.1);
    REQUIRE(outline.has_value());
    FillSvgContours(*outline, SvgFillRule::kNonZero, {0, 0, 8, 8});
  }
  // Points so close that one divided by their distance overflows.
  const std::vector<SvgContour> close = {{.points = {{0, 0}, {5e-324, 0}, {1, 0}}}};
  const auto outline = StrokeSvgContours(close, {.width = 2}, 0);
  REQUIRE(outline.has_value());
  CheckArea(FillSvgContours(*outline, SvgFillRule::kNonZero, kClip), 2);
}

}  // namespace
}  // namespace mimikit
