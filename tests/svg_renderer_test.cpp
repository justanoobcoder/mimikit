#include "image/svg_renderer.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include <doctest/doctest.h>

#include "image/decoder.hpp"
#include "image/svg_document.hpp"

namespace mimikit {
namespace {

using Rgba = std::array<uint8_t, 4>;

constexpr Rgba kClear{0, 0, 0, 0};
constexpr Rgba kBlack{0, 0, 0, 255};
constexpr Rgba kRed{255, 0, 0, 255};
constexpr Rgba kGreen{0, 128, 0, 255};
constexpr Rgba kBlue{0, 0, 255, 255};

struct Picture {
  PixelSize size{};
  std::vector<uint8_t> bytes{};
  std::string error{};

  Rgba At(uint32_t x, uint32_t y) const {
    REQUIRE(x < size.width);
    REQUIRE(y < size.height);
    const size_t at = ((size_t{y} * size.width) + x) * 4;
    REQUIRE(at + 3 < bytes.size());
    return {bytes[at], bytes[at + 1], bytes[at + 2], bytes[at + 3]};
  }

  // The number of pixels covered, counting each by its alpha.
  double Coverage() const {
    double sum = 0;
    for (size_t i = 3; i < bytes.size(); i += 4) {
      sum += bytes[i] / 255.0;
    }
    return sum;
  }
};

Picture Draw(std::string_view svg, PixelSize size, uint64_t max_work = kMaxSvgWork) {
  Picture picture{.size = size};
  const auto document = SvgDocument::Parse(svg);
  if (!document) {
    picture.error = document.error().message;
    return picture;
  }
  auto bytes = DrawSvg(*document, size, max_work);
  if (!bytes) {
    picture.error = bytes.error().message;
    return picture;
  }
  picture.bytes = std::move(*bytes);
  return picture;
}

// Draws `content` in an SVG of 16 x 16 pixels.
Picture Draw16(std::string_view content) {
  const Picture picture =
    Draw(std::format(R"x(<svg width="16" height="16">{}</svg>)x", content), {16, 16});
  CHECK(picture.error == "");
  return picture;
}

std::string Repeat(std::string_view text, int count) {
  std::string repeated;
  for (int i = 0; i < count; ++i) {
    repeated += text;
  }
  return repeated;
}

SvgSize Measure(std::string_view svg) {
  const auto document = SvgDocument::Parse(svg);
  REQUIRE(document.has_value());
  const auto size = MeasureSvg(*document);
  return size ? *size : SvgSize{};
}

TEST_CASE("Natural size of an SVG") {
  const auto check = [](std::string_view root, double width, double height) {
    CAPTURE(root);
    const SvgSize size = Measure(std::format("<svg {}></svg>", root));
    CHECK(size.width == doctest::Approx(width));
    CHECK(size.height == doctest::Approx(height));
  };
  check(R"x(width="24" height="32px")x", 24, 32);
  check(R"x(width="1in" height="2em")x", 96, 32);
  check(R"x(viewBox="0 0 48 24")x", 48, 24);
  check(R"x(width="12" viewBox="0 0 48 24")x", 12, 6);
  check(R"x(height="12" viewBox="0 0 48 24")x", 24, 12);
  check(R"x(width="100%" height="100%" viewBox="0 0 48 24")x", 48, 24);
  check(R"x(width="0" height="-3" viewBox="0 0 8 9")x", 8, 9);
  check("", 0, 0);
  check(R"x(width="10")x", 0, 0);
  // Without a size and a viewBox, how far the shapes reach.
  const SvgSize shapes =
    Measure(R"x(<svg><rect x="2" y="3" width="10" height="20"/><g transform="translate(20)">
      <path d="M0 0h5v5" stroke="red" stroke-width="2" stroke-linejoin="round"/></g></svg>)x");
  CHECK(shapes.width == 26);
  CHECK(shapes.height == 23);
}

TEST_CASE("A picture is stretched to the size wanted") {
  const Picture picture =
    Draw(R"x(<svg width="4" height="4"><rect width="2" height="4" fill="red"/></svg>)x", {16, 8});
  CHECK(picture.At(7, 7) == kRed);
  CHECK(picture.At(8, 0) == kClear);
  CHECK(picture.Coverage() == 64);
}

TEST_CASE("Shapes") {
  CHECK(Draw16(R"x(<rect x="2" y="3" width="4" height="5"/>)x").Coverage() == 20);
  CHECK(Draw16(R"x(<rect x="50%" width="50%" height="100%"/>)x").Coverage() == 128);
  // One radius stands for both, and each is at most half of its side.
  const double rounded = Draw16(R"x(<rect width="16" height="16" rx="4"/>)x").Coverage();
  CHECK(rounded == doctest::Approx(256 - (16 * (4 - 3.14159))).epsilon(0.005));
  CHECK(Draw16(R"x(<rect width="16" height="16" ry="4" rx="auto"/>)x").Coverage() == rounded);
  CHECK(Draw16(R"x(<rect width="16" height="16" rx="4" ry="0"/>)x").Coverage() == 256);
  CHECK(Draw16(R"x(<circle cx="8" cy="8" r="6"/>)x").Coverage() ==
        doctest::Approx(3.14159 * 36).epsilon(0.02));
  CHECK(Draw16(R"x(<ellipse cx="8" cy="8" rx="8" ry="4"/>)x").Coverage() ==
        doctest::Approx(3.14159 * 32).epsilon(0.01));
  CHECK(
    Draw16(R"x(<line x1="1" y1="8" x2="11" y2="8" stroke="red" stroke-width="2"/>)x").Coverage() ==
    20);
  CHECK(Draw16(R"x(<polyline points="0,0 8,0 8,8 0"/>)x").Coverage() ==
        doctest::Approx(32).epsilon(0.01));
  CHECK(Draw16(R"x(<polygon points="2 2 10 2 10 10" fill="none" stroke="red"/>)x").Coverage() ==
        doctest::Approx(27.3).epsilon(0.05));
  CHECK(Draw16(R"x(<path d="M0 0H8V8H0Z"/>)x").Coverage() == 64);
  CHECK(Draw16(R"x(<path d="M0 0H8V8H0ZZM2 2V6H6V2Z"/>)x").Coverage() == 48);
  // A circle begins at the right and goes down first.
  const Picture dash = Draw16(
    R"x(<circle cx="8" cy="8" r="6" fill="none" stroke="red" stroke-width="2"
       stroke-dasharray="9 100"/>)x");
  CHECK(dash.At(12, 12)[3] > 200);
  CHECK(dash.At(12, 3) == kClear);
}

TEST_CASE("Paint and inheritance") {
  const auto pixel = [](std::string_view content) { return Draw16(content).At(8, 8); };
  constexpr std::string_view kRect = R"x(<rect width="16" height="16"/>)x";
  CHECK(pixel(kRect) == kBlack);
  CHECK(pixel(std::format(R"x(<g fill="red">{}</g>)x", kRect)) == kRed);
  CHECK(pixel(std::format(R"x(<g fill="red"><g style="fill: nonsense">{}</g></g>)x", kRect)) ==
        kRed);
  CHECK(pixel(std::format(R"x(<g color="blue"><g fill="currentColor">{}</g></g>)x", kRect)) ==
        kBlue);
  // The color of the element that is painted counts.
  CHECK(pixel(R"x(<g fill="currentColor" color="red">
                   <rect width="16" height="16" color="blue"/></g>)x") == kBlue);
  CHECK(pixel(R"x(<style>.a{color:red}</style>
                 <rect class="a" color="blue" fill="currentColor" width="16" height="16"/>)x") ==
        kRed);
  CHECK(pixel(R"x(<g fill="red"><rect width="16" height="16" fill="inherit"/></g>)x") == kRed);
  CHECK(pixel(R"x(<rect width="16" height="16" fill="none"/>)x") == kClear);
  CHECK(pixel(R"x(<rect width="16" height="16" fill="url(#gone) red"/>)x") == kRed);
  CHECK(pixel(R"x(<rect width="16" height="16" fill="url(#gone)"/>)x") == kClear);
  CHECK(pixel(R"x(<pattern id="p"/><rect width="16" height="16" fill="url(#p) red"/>)x") == kRed);
  CHECK(pixel(R"x(<rect width="16" height="16" fill="red" fill-opacity="50%"/>)x") ==
        Rgba{128, 0, 0, 128});
  CHECK(pixel(R"x(<g visibility="hidden"><rect width="16" height="16"/></g>)x") == kClear);
  CHECK(pixel(R"x(<g visibility="hidden">
                   <rect width="16" height="16" visibility="visible"/></g>)x") == kBlack);
  CHECK(pixel(R"x(<g display="none"><rect width="16" height="16" display="inline"/></g>)x") ==
        kClear);
  CHECK(pixel(R"x(<path d="M0 0H16V16H0ZM4 4H12V12H4Z" fill-rule="evenodd"/>)x") == kClear);
  // The stroke goes over the fill.
  const Picture both = Draw16(
    R"x(<rect x="4" y="4" width="8" height="8" fill="red" stroke="blue" stroke-width="2"/>)x");
  CHECK(both.At(4, 8) == kBlue);
  CHECK(both.At(3, 8) == kBlue);
  CHECK(both.At(8, 8) == kRed);
}

TEST_CASE("Values of all properties") {
  const auto fill = [](std::string_view value) {
    return Draw16(std::format(R"x(<g fill="red"><rect width="16" height="16" fill="blue"
                                  style="fill:{}"/></g>)x",
                              value))
      .At(8, 8);
  };
  CHECK(fill("inherit") == kRed);
  CHECK(fill("unset") == kRed);
  CHECK(fill("initial") == kBlack);
  CHECK(fill("nope") == kBlue);
  // One that is not inherited by itself.
  const auto opacity = [](std::string_view value) {
    return Draw16(std::format(R"x(<g opacity="0"><g/></g><g opacity="0.5"><rect width="16"
                                  height="16" opacity="0.1" style="opacity:{}"/></g>)x",
                              value))
      .At(8, 8)[3];
  };
  CHECK(opacity("unset") == 128);
  CHECK(opacity("initial") == 128);
  CHECK(opacity("inherit") == 64);
}

TEST_CASE("Stroke properties") {
  const auto coverage = [](std::string_view attributes) {
    return Draw16(std::format(R"x(<path d="M2 8H14" stroke="red" {}/>)x", attributes)).Coverage();
  };
  CHECK(coverage(R"x(stroke-width="2")x") == 24);
  CHECK(coverage(R"x(stroke-width="2" stroke-linecap="square")x") == 28);
  CHECK(coverage(R"x(stroke-width="2" stroke-dasharray="2 2")x") == 12);
  CHECK(coverage(R"x(stroke-width="2" stroke-dasharray="2,2" stroke-dashoffset="2")x") == 12);
  CHECK(coverage(R"x(stroke-width="2" stroke-dasharray="2 -2")x") == 24);
  CHECK(coverage(R"x(stroke-width="0")x") == 0);
  // A stroke is as wide in user space as it says, then transformed.
  CHECK(Draw16(R"x(<path transform="scale(4 1)" d="M2 0V16" stroke="red"/>)x").Coverage() == 64);
}

TEST_CASE("Paint order") {
  // The inner half of the stroke, at 5, is over the fill or under it.
  const auto draw = [](std::string_view order) {
    return Draw16(std::format(R"x(<g style="paint-order:{}"><rect x="4" y="4" width="8" height="8"
                                  fill="blue" stroke="red" stroke-width="4"/></g>)x",
                              order));
  };
  for (const std::string_view order : {"normal", "fill", "fill stroke", "stroke stroke", "x"}) {
    CAPTURE(order);
    CHECK(draw(order).At(5, 5) == kRed);
  }
  for (const std::string_view order : {"stroke", "Stroke  fill"}) {
    CAPTURE(order);
    CHECK(draw(order).At(5, 5) == kBlue);
    CHECK(draw(order).At(3, 3) == kRed);
  }
}

TEST_CASE("Markers are at the vertices") {
  // Each is a square of one pixel, right below its vertex.
  const auto draw = [](std::string_view shape) {
    return Draw16(std::format(R"x(<marker id="s" markerUnits="userSpaceOnUse"><rect width="1"
      height="1" fill="red"/></marker><marker id="m" markerUnits="userSpaceOnUse"><rect width="1"
      height="1" fill="green"/></marker><marker id="e" markerUnits="userSpaceOnUse"><rect width="1"
      height="1" fill="blue"/></marker><g fill="none" marker-start="url(#s)" marker-mid="url(#m)"
      marker-end="url(#e)">{}</g>)x",
                              shape));
  };
  const Picture line = draw(R"x(<line x1="2" y1="2" x2="9" y2="4"/>)x");
  CHECK(line.At(2, 2) == kRed);
  CHECK(line.At(9, 4) == kBlue);
  CHECK(line.Coverage() == 2);
  const Picture polyline = draw(R"x(<polyline points="1 1 5 1 5 5"/>)x");
  CHECK(polyline.At(1, 1) == kRed);
  CHECK(polyline.At(5, 1) == kGreen);
  CHECK(polyline.At(5, 5) == kBlue);
  // The last vertex of a closed one is at its start.
  const Picture polygon = draw(R"x(<polygon points="1 1 5 1 5 5"/>)x");
  CHECK(polygon.At(1, 1) == kBlue);
  CHECK(polygon.At(5, 5) == kGreen);
  CHECK(polygon.Coverage() == 3);
  // An arc has no vertices of its own, and each contour has some.
  const Picture path = draw(R"x(<path d="M2 8A4 4 0 1 1 10 8M12 2v2zh3"/>)x");
  CHECK(path.At(2, 8) == kRed);
  CHECK(path.At(10, 8) == kGreen);
  CHECK(path.At(12, 2) == kGreen);
  CHECK(path.At(12, 4) == kGreen);
  CHECK(path.At(15, 2) == kBlue);
  CHECK(path.Coverage() == 5);
  // Other shapes have none, and neither has what is not seen.
  CHECK(draw(R"x(<rect width="4" height="4"/><circle r="4"/>)x").Coverage() == 0);
  CHECK(draw(R"x(<path d="M2 2h4" visibility="hidden"/>)x").Coverage() == 0);
  CHECK(draw(R"x(<path d="M2 2h4" style="marker:none"/>)x").Coverage() == 0);
  CHECK(draw(R"x(<path d="M2 2h4v4" style="marker:url(#e)"/>)x").At(2, 2) == kBlue);
}

TEST_CASE("The size, place and direction of a marker") {
  // An arrow whose tip is at the vertex: red at the back, and blue at the tip.
  const auto draw = [](std::string_view marker, std::string_view shape) {
    return Draw16(std::format(R"x(<defs stroke="none"><marker id="a" {}><rect width="1" height="2"
      fill="red"/><rect x="1" width="1" height="2" fill="blue"/></marker></defs>{})x",
                              marker, shape));
  };
  const std::string_view right = R"x(<path d="M2 8H10" marker-end="url(#a)"/>)x";
  const std::string_view units = R"x(markerUnits="userSpaceOnUse" refX="2" refY="1" )x";
  const auto oriented = [&](std::string_view orient, std::string_view shape) {
    return draw(std::format(R"x({} orient="{}")x", units, orient), shape);
  };
  const Picture ahead = oriented("auto", right);
  CHECK(ahead.At(8, 7) == kRed);
  CHECK(ahead.At(9, 8) == kBlue);
  CHECK(ahead.Coverage() == 4);
  const Picture down = oriented("auto", R"x(<path d="M8 2V10" marker-end="url(#a)"/>)x");
  CHECK(down.At(7, 9) == kBlue);
  CHECK(down.At(8, 8) == kRed);
  for (const std::string_view angle : {"90", "90deg", "100grad", "0.25turn", "450"}) {
    CAPTURE(angle);
    CHECK(oriented(angle, right).At(10, 7) == kBlue);
    CHECK(oriented(angle, right).At(10, 6) == kRed);
  }
  CHECK(oriented("x", right).At(9, 8) == kBlue);
  const std::string_view both =
    R"x(<path d="M4 8H12" marker-start="url(#a)" marker-end="url(#a)"/>)x";
  CHECK(oriented("auto", both).At(3, 8) == kBlue);
  const Picture reversed = oriented("auto-start-reverse", both);
  CHECK(reversed.At(4, 8) == kBlue);
  CHECK(reversed.At(5, 8) == kRed);
  CHECK(reversed.At(11, 8) == kBlue);
  // By itself it is scaled by the width of the stroke, even without a stroke.
  const Picture scaled = draw(R"x(refX="2" refY="1")x", R"x(<path d="M2 8H10" stroke-width="2"
                                                            marker-end="url(#a)"/>)x");
  CHECK(scaled.At(6, 6) == kRed);
  CHECK(scaled.At(9, 9) == kBlue);
  CHECK(scaled.Coverage() == 16);
  // The viewBox is put into the size, and the reference is within it.
  const Picture box = draw(R"x(markerUnits="userSpaceOnUse" viewBox="0 0 2 2" markerWidth="4"
                               markerHeight="4" refX="2" refY="1")x",
                           right);
  CHECK(box.At(6, 6) == kRed);
  CHECK(box.At(9, 9) == kBlue);
  CHECK(box.Coverage() == 16);
  // It is cut at its size, unless it says otherwise.
  const std::string_view narrow = R"x(markerUnits="userSpaceOnUse" markerWidth="1" )x";
  CHECK(draw(narrow, right).Coverage() == 2);
  CHECK(draw(std::string(narrow) + R"x(overflow="visible")x", right).Coverage() == 4);
  CHECK(draw(R"x(markerWidth="0")x", right).Coverage() == 0);
}

TEST_CASE("Markers count for the size of an SVG that has none") {
  const SvgSize size = Measure(R"x(<svg><marker id="m" markerUnits="userSpaceOnUse"
    markerWidth="4" markerHeight="4"><rect width="4" height="4"/></marker>
    <path d="M5 5h10v10" marker-mid="url(#m)" marker-end="url(#m)"/></svg>)x");
  CHECK(size.width == 19);
  CHECK(size.height == 19);
}

TEST_CASE("Markers take part in the paint of a shape") {
  const std::string_view marker = R"x(<marker id="a" markerUnits="userSpaceOnUse" refX="1" refY="1"
    overflow="visible"><rect width="2" height="2" fill="red"/></marker>)x";
  const auto draw = [marker](std::string_view content) {
    return Draw16(std::string(marker).append(content));
  };
  // Layers have room for them, and are drawn as one.
  const Picture group = draw(R"x(<g opacity="0.5"><path d="M4 4h8" marker-end="url(#a)"/></g>)x");
  CHECK(group.Coverage() == doctest::Approx(2).epsilon(0.02));
  const Picture shape = draw(R"x(<path d="M0 4h12v8h-12z" opacity="0.5" marker-mid="url(#a)"/>)x");
  CHECK(shape.At(11, 4)[3] == 128);
  CHECK(shape.At(12, 3)[3] == 128);
  // Under the fill if asked for.
  const std::string_view square = R"x(<path d="M4 4h8v8h-8z" paint-order="{}" fill="blue"
                                       marker-mid="url(#a)"/>)x";
  const auto ordered = [&](std::string_view order) {
    std::string content(square);
    return draw(content.replace(content.find("{}"), 2, order));
  };
  CHECK(ordered("normal").At(11, 4) == kRed);
  CHECK(ordered("markers").At(11, 4) == kBlue);
  CHECK(ordered("markers").At(12, 3) == kRed);
  CHECK(ordered("stroke markers").At(11, 4) == kBlue);
  // The style of what is in it comes from where the marker is.
  CHECK(Draw16(R"x(<g fill="green"><marker id="b" markerUnits="userSpaceOnUse"><rect width="2"
                   height="2"/></marker></g><path d="M4 4h8" fill="red" marker-end="url(#b)"/>)x")
          .At(12, 4) == kGreen);
}

TEST_CASE("Dashes in the units of pathLength") {
  const auto covered = [](std::string_view attributes) {
    return Draw16(
             std::format(R"x(<path d="M0 8H16" stroke="red" stroke-width="2" {}/>)x", attributes))
      .Coverage();
  };
  // Half of the path is one dash.
  CHECK(covered(R"x(pathLength="100" stroke-dasharray="50 50")x") == 16);
  CHECK(covered(R"x(pathLength="100" stroke-dasharray="50 50" stroke-dashoffset="-25")x") == 16);
  CHECK(covered(R"x(pathLength="2" stroke-dasharray="1")x") == 16);
  for (const std::string_view ignored : {"0", "-4", "4px", "x", ""}) {
    CAPTURE(ignored);
    CHECK(covered(std::format(R"x(pathLength="{}" stroke-dasharray="4 12")x", ignored)) == 8);
  }
  // A rectangle of a length of 40.
  CHECK(Draw16(R"x(<rect x="3" y="3" width="10" height="10" fill="none" stroke="red"
                         stroke-width="2" pathLength="4" stroke-dasharray="1 3"/>)x")
          .Coverage() == doctest::Approx(20).epsilon(0.1));
}

TEST_CASE("Transforms") {
  const auto at = [](std::string_view transform, uint32_t x, uint32_t y) {
    return Draw16(std::format(R"x(<rect width="2" height="4" transform="{}"/>)x", transform))
      .At(x, y)[3];
  };
  CHECK(at("translate(8, 6)", 9, 9) == 255);
  CHECK(at("scale(4)", 7, 15) == 255);
  CHECK(at("rotate(90) translate(0 -8)", 7, 1) == 255);
  CHECK(at("rotate(180 8 8)", 15, 15) == 255);
  CHECK(at("matrix(1 0 0 1 4 4)", 5, 7) == 255);
  CHECK(at("skewX(45)", 4, 3) == 255);
  CHECK(at("skewY(45)", 1, 4) == 255);
  // A list with a mistake is the identity.
  CHECK(at("translate(8) oops", 0, 0) == 255);
  CHECK(at("translate(8", 0, 0) == 255);
  // Nothing is left of a shape that is flattened to nothing.
  CHECK(Draw16(R"x(<rect width="16" height="16" transform="scale(0 1)"/>)x").Coverage() == 0);
}

TEST_CASE("A transform on the root is around the middle") {
  const auto draw = [](std::string_view attributes, PixelSize size) {
    return Draw(
      std::format(R"x(<svg {}><rect width="4" height="2" fill="red"/></svg>)x", attributes), size);
  };
  // The rectangle at the top left goes to the bottom right, or to the top right.
  const Picture half = draw(R"x(width="16" height="8" transform="rotate(180)")x", {16, 8});
  CHECK(half.At(0, 0) == kClear);
  CHECK(half.At(12, 6) == kRed);
  CHECK(half.Coverage() == doctest::Approx(8).epsilon(0.01));
  const Picture quarter =
    draw(R"x(width="8" height="8" viewBox="0 0 16 16" transform="rotate(90)")x", {16, 16});
  CHECK(quarter.At(15, 0) == kRed);
  CHECK(quarter.At(14, 3) == kRed);
  CHECK(quarter.At(13, 0) == kClear);
  CHECK(quarter.At(0, 0) == kClear);
}

TEST_CASE("Nested viewports, symbol and use") {
  const Picture nested = Draw16(
    R"x(<svg x="4" y="4" width="8" height="8" viewBox="0 0 2 2">
         <rect x="-9" y="-9" width="20" height="20" fill="red"/></svg>)x");
  CHECK(nested.Coverage() == 64);
  CHECK(nested.At(4, 4) == kRed);
  // Percentages refer to the viewport.
  CHECK(
    Draw16(R"x(<svg width="8" height="8"><rect width="50%" height="50%"/></svg>)x").Coverage() ==
    16);
  const auto aspect = [](std::string_view how) {
    return Draw16(std::format(
      R"x(<svg viewBox="0 0 2 4" preserveAspectRatio="{}"><rect width="2" height="4"/></svg>)x",
      how));
  };
  CHECK(aspect("").At(4, 0) == kBlack);
  CHECK(aspect("").At(3, 0) == kClear);
  CHECK(aspect("xMinYMin").At(0, 0) == kBlack);
  CHECK(aspect("xMaxYMax meet").At(15, 0) == kBlack);
  CHECK(aspect("none").Coverage() == 256);
  CHECK(aspect("xMidYMid slice").Coverage() == 256);

  const Picture used = Draw16(
    R"x(<defs><rect id="r" width="4" height="4"/></defs>
       <use href="#r" fill="red" x="2" y="2"/><use xlink:href="#r" x="8" transform="translate(0 8)"/>)x");
  CHECK(used.At(2, 2) == kRed);
  CHECK(used.At(8, 8) == kBlack);
  CHECK(used.Coverage() == 32);
  const Picture symbol = Draw16(
    R"x(<symbol id="s" viewBox="0 0 1 1"><rect width="3" height="3"/></symbol>
       <use href="#s" x="4" y="4" width="8" height="8"/>)x");
  CHECK(symbol.Coverage() == 64);
  CHECK(symbol.At(4, 4) == kBlack);
  // Neither definitions nor what is in them are drawn by themselves.
  CHECK(Draw16(R"x(<defs><rect width="16" height="16"/></defs><symbol><rect width="9" height="9"/>
                    </symbol><clipPath><rect width="9" height="9"/></clipPath>
                    <mask><rect width="9" height="9"/></mask>
                    <text>hi</text><image href="a.png" width="9" height="9"/>)x")
          .Coverage() == 0);
}

TEST_CASE("A nested viewport with a visible overflow does not cut") {
  for (const std::string_view overflow :
       {R"x(overflow="visible")x", R"x(overflow="auto")x", R"x(style="overflow: visible")x"}) {
    CAPTURE(overflow);
    CHECK(Draw16(std::format(R"x(<svg width="4" height="4" {}><rect width="8" height="8"/></svg>)x",
                             overflow))
            .Coverage() == 64);
    CHECK(Draw16(std::format(R"x(<symbol id="s" {}><rect width="8" height="8"/></symbol>
                                 <use href="#s" width="4" height="4"/>)x",
                             overflow))
            .Coverage() == 64);
  }
  CHECK(
    Draw16(R"x(<svg width="4" height="4" overflow="hidden"><rect width="8" height="8"/></svg>)x")
      .Coverage() == 16);
}

TEST_CASE("A switch draws the first child that fits") {
  const auto draw = [](std::string_view children) {
    return Draw16(std::format(R"x(<switch>{}<rect width="16" height="16" fill="red"/>
                                  <rect width="16" height="16" fill="blue"/></switch>)x",
                              children))
      .At(8, 8);
  };
  CHECK(draw("") == kRed);
  CHECK(draw(R"x(<foreignObject width="16" height="16"/><title>t</title><defs/>)x") == kRed);
  const auto green = [&](std::string_view condition) {
    return draw(std::format(R"x(<rect width="16" height="16" fill="green" {}/>)x", condition)) ==
           kGreen;
  };
  CHECK(green(""));
  CHECK(green(R"x(requiredFeatures="http://www.w3.org/TR/SVG11/feature#Shape")x"));
  CHECK(green(R"x(systemLanguage="vi, en-US")x"));
  CHECK_FALSE(green(R"x(systemLanguage="vi, eng")x"));
  CHECK_FALSE(green(R"x(requiredExtensions="http://www.w3.org/1999/xhtml")x"));
  CHECK_FALSE(green(R"x(systemLanguage="")x"));
  CHECK_FALSE(green(R"x(requiredExtensions="")x"));
  // The conditions count outside of a switch too.
  CHECK(Draw16(R"x(<rect width="4" height="4" systemLanguage="fr"/><g opacity="0.5"
                   requiredExtensions="x"><rect width="4" height="4"/></g><clipPath id="c"><rect
                   width="16" height="16" systemLanguage="fr"/></clipPath><rect width="4" height="4"
                   clip-path="url(#c)"/>)x")
          .Coverage() == 0);
  CHECK(Draw16(R"x(<defs><rect id="r" width="16" height="16" systemLanguage="fr"/></defs><clipPath
                   id="c"><use href="#r"/></clipPath><rect width="4" height="4"
                   clip-path="url(#c)"/>)x")
          .Coverage() == 0);
  // One that shows nothing is chosen all the same.
  CHECK(draw("<g/>") == kClear);
  CHECK(draw(R"x(<rect display="none"/>)x") == kClear);
  // Its bounds are those of what it draws.
  CHECK(Draw16(R"x(<switch opacity="0.5"><rect width="4" height="4"/><rect width="16"
                   height="16"/></switch>)x")
          .Coverage() == doctest::Approx(8).epsilon(0.01));
}

TEST_CASE("Opacity of groups") {
  // Where the two overlap, the upper one hides the lower one, then both are half transparent.
  const Picture group = Draw16(
    R"x(<g opacity="0.5"><rect width="12" height="16" fill="red"/>
         <rect x="4" width="12" height="16" fill="blue"/></g>)x");
  CHECK(group.At(2, 2) == Rgba{128, 0, 0, 128});
  CHECK(group.At(8, 2) == Rgba{0, 0, 128, 128});
  CHECK(Draw16(R"x(<rect width="16" height="16" opacity="0.5"/>)x").At(1, 1) == Rgba{0, 0, 0, 128});
  const Picture shape = Draw16(
    R"x(<rect x="4" y="4" width="8" height="8" fill="red" stroke="blue" stroke-width="2"
         opacity="0.5"/>)x");
  CHECK(shape.At(4, 8) == Rgba{0, 0, 128, 128});
  CHECK(Draw16(R"x(<g opacity="0"><rect width="16" height="16"/></g>)x").Coverage() == 0);
}

TEST_CASE("Gradients") {
  const auto draw = [](std::string_view defs) {
    return Draw16(std::format(R"x({}<rect width="16" height="16" fill="url(#g)"/>)x", defs));
  };
  constexpr std::string_view kStops =
    R"x(<stop offset="0" stop-color="red"/><stop offset="100%" stop-color="blue"/>)x";
  const Picture across =
    draw(std::format(R"x(<linearGradient id="g">{}</linearGradient>)x", kStops));
  CHECK(across.At(0, 8)[0] > 240);
  CHECK(across.At(15, 8)[2] > 240);
  CHECK(across.At(7, 3)[0] == doctest::Approx(135).epsilon(0.02));
  CHECK(across.At(7, 3) == across.At(7, 12));

  const Picture down = draw(std::format(
    R"x(<linearGradient id="g" gradientTransform="rotate(90)">{}</linearGradient>)x", kStops));
  CHECK(down.At(8, 0)[0] > 240);
  CHECK(down.At(8, 15)[2] > 240);

  // Coordinates and stops come through href.
  const Picture chain = draw(std::format(
    R"x(<linearGradient id="a" x2="0" y2="8" gradientUnits="userSpaceOnUse">{}</linearGradient>
       <linearGradient id="g" href="#a"/>)x",
    kStops));
  CHECK(chain.At(2, 15) == kBlue);
  CHECK(chain.At(2, 4)[0] == doctest::Approx(112).epsilon(0.05));

  const auto spread = [&](std::string_view method) {
    return draw(std::format(
      R"x(<linearGradient id="g" x2="4" gradientUnits="userSpaceOnUse" spreadMethod="{}">{}
         </linearGradient>)x",
      method, kStops));
  };
  CHECK(spread("pad").At(9, 0) == kBlue);
  CHECK(spread("repeat").At(8, 0)[0] > 200);
  CHECK(spread("reflect").At(8, 0)[0] > 200);
  CHECK(spread("repeat").At(7, 0)[2] > 200);
  CHECK(spread("reflect").At(4, 0)[2] > 200);

  const Picture radial =
    draw(std::format(R"x(<radialGradient id="g">{}</radialGradient>)x", kStops));
  CHECK(radial.At(8, 8)[0] > 230);
  CHECK(radial.At(0, 0) == kBlue);
  const Picture focal =
    draw(std::format(R"x(<radialGradient id="g" fx="0.25" fr="0.1">{}</radialGradient>)x", kStops));
  CHECK(focal.At(4, 8)[0] == 255);
  CHECK(focal.At(8, 8)[2] > 50);

  // Hard stops, and offsets that go back.
  const Picture hard = draw(
    R"x(<linearGradient id="g"><stop offset="0.5" stop-color="red"/>
         <stop offset="0.2" stop-color="blue"/></linearGradient>)x");
  CHECK(hard.At(7, 0) == kRed);
  CHECK(hard.At(8, 0) == kBlue);
  const Picture faded = draw(
    R"x(<linearGradient id="g"><stop offset="0" stop-color="red" stop-opacity="0.5"/>
       </linearGradient>)x");
  CHECK(faded.At(3, 3) == Rgba{128, 0, 0, 128});
  CHECK(draw(R"x(<g color="green"><linearGradient id="g">
                  <stop stop-color="currentColor"/></linearGradient></g>)x")
          .At(3, 3) == kGreen);
  CHECK(draw(R"x(<linearGradient id="g"/>)x").Coverage() == 0);
  // Without a height, there is no bounding box to lay the gradient on.
  const Picture line = Draw16(std::format(
    R"x(<linearGradient id="g">{}</linearGradient>
       <path d="M0 8H16" stroke="url(#g) green" stroke-width="4"/>)x",
    kStops));
  CHECK(line.At(8, 8) == kGreen);
  CHECK(draw(R"x(<linearGradient id="g" href="#g"/>)x").Coverage() == 0);
}

TEST_CASE("A path that only moves has no part in a bounding box") {
  CHECK(Draw16(R"x(<clipPath id="c" clipPathUnits="objectBoundingBox">
                     <rect width="0.5" height="1"/></clipPath>
                   <g clip-path="url(#c)"><path d="M0 0"/><rect x="8" width="8" height="16"/></g>)x")
          .Coverage() == 64);
}

TEST_CASE("Clip paths") {
  constexpr std::string_view kClipped =
    R"x(<rect width="16" height="16" fill="red" clip-path="url(#c)"/>)x";
  const auto draw = [&](std::string_view defs) {
    return Draw16(std::format("{}{}", defs, kClipped));
  };
  CHECK(draw(R"x(<clipPath id="c"><rect width="4" height="4"/></clipPath>)x").Coverage() == 16);
  // The union of the shapes, also of those that a <use> draws.
  CHECK(draw(R"x(<defs><rect id="r" width="4" height="4"/></defs><clipPath id="c">
                  <rect width="4" height="4"/><use href="#r" x="8"/><rect width="2" height="2"/>
                  <text>x</text></clipPath>)x")
          .Coverage() == 32);
  CHECK(draw(R"x(<clipPath id="c" clipPathUnits="objectBoundingBox">
                  <rect width="0.5" height="1"/></clipPath>)x")
          .Coverage() == 128);
  CHECK(draw(R"x(<clipPath id="c" transform="translate(8 8)"><rect width="16" height="16"/>
                </clipPath>)x")
          .Coverage() == 64);
  CHECK(draw(R"x(<clipPath id="c"><path d="M0 0H8V8H0ZM2 2H6V6H2Z" clip-rule="evenodd"/>
                </clipPath>)x")
          .Coverage() == 48);
  CHECK(draw(R"x(<clipPath id="d"><rect width="8" height="16"/></clipPath>
                <clipPath id="c" clip-path="url(#d)"><rect width="16" height="8"/></clipPath>)x")
          .Coverage() == 64);
  CHECK(draw(R"x(<clipPath id="d"><rect width="2" height="2"/></clipPath>
                <clipPath id="c"><rect width="8" height="8" clip-path="url(#d)"/>
                <rect x="8" width="4" height="4"/></clipPath>)x")
          .Coverage() == 20);
  CHECK(draw(R"x(<defs><rect id="r" width="8" height="8"/></defs>
                <clipPath id="d"><rect width="2" height="2"/></clipPath>
                <clipPath id="c"><use href="#r" clip-path="url(#d)"/></clipPath>)x")
          .Coverage() == 4);
  CHECK(draw(R"x(<clipPath id="c"/>)x").Coverage() == 0);
  // What is not a clip path is ignored.
  CHECK(draw(R"x(<mask id="c"/>)x").Coverage() == 256);
  CHECK(draw("").Coverage() == 256);
  // A clip path cuts a group as one.
  CHECK(Draw16(R"x(<clipPath id="c"><rect width="4" height="4"/></clipPath>
                  <g clip-path="url(#c)"><rect width="16" height="2"/>
                  <rect y="2" width="16" height="14"/></g>)x")
          .Coverage() == 16);
  // One within itself is not followed again.
  CHECK(draw(R"x(<clipPath id="c" clip-path="url(#c)"><rect width="4" height="4"
                  clip-path="url(#c)"/></clipPath>)x")
          .Coverage() == 16);
  CHECK(draw(R"x(<clipPath id="c" clip-path="url(#d)"><rect width="4" height="4"/></clipPath>
                <clipPath id="d" clip-path="url(#c)"><rect width="8" height="8"/></clipPath>)x")
          .Coverage() == 16);
}

TEST_CASE("Masks") {
  const auto draw = [](std::string_view defs) {
    return Draw16(
      std::format(R"x({}<rect width="16" height="16" fill="red" mask="url(#m)"/>)x", defs));
  };
  CHECK(draw(R"x(<mask id="m"><rect width="8" height="16" fill="white"/></mask>)x").Coverage() ==
        128);
  // The luminance of green, or with mask-type the alpha.
  CHECK(draw(R"x(<mask id="m"><rect width="16" height="16" fill="#0f0"/></mask>)x").At(1, 1)[3] ==
        182);
  CHECK(draw(R"x(<mask id="m" mask-type="alpha"><rect width="16" height="16" fill="#000"
                  opacity="0.5"/></mask>)x")
          .At(1, 1) == Rgba{128, 0, 0, 128});
  CHECK(draw(R"x(<mask id="m" x="0" y="0" width="0.5" height="0.25">
                  <rect width="16" height="16" fill="white"/></mask>)x")
          .Coverage() == 32);
  CHECK(draw(R"x(<mask id="m" maskUnits="userSpaceOnUse" x="0" y="0" width="4" height="4">
                  <rect width="16" height="16" fill="white"/></mask>)x")
          .Coverage() == 16);
  CHECK(draw(R"x(<mask id="m" maskContentUnits="objectBoundingBox">
                  <rect width="0.5" height="0.5" fill="white"/></mask>)x")
          .Coverage() == 64);
  CHECK(draw(R"x(<mask id="n"><rect width="16" height="8" fill="white"/></mask>
                <mask id="m" mask="url(#n)"><rect width="8" height="16" fill="white"/></mask>)x")
          .Coverage() == 64);
  CHECK(draw(R"x(<mask id="m" mask="url(#m)"><rect width="8" height="16" fill="white"
                  mask="url(#m)"/></mask>)x")
          .Coverage() == 128);
  CHECK(draw(R"x(<mask id="m"/>)x").Coverage() == 0);
  CHECK(draw(R"x(<clipPath id="m"/>)x").Coverage() == 256);
}

// Returns the error of drawing `content` at `side` pixels.
std::string ErrorOf(std::string_view content, uint32_t side = 16, uint64_t max_work = kMaxSvgWork) {
  return Draw(std::format(R"x(<svg width="16" height="16">{}</svg>)x", content), {side, side},
              max_work)
    .error;
}

TEST_CASE("References that go around end") {
  for (const std::string_view content :
       {R"x(<use id="a" href="#a"/>)x", R"x(<use id="a" href="#b"/><use id="b" href="#a"/>)x",
        R"x(<g id="a"><rect width="1" height="1"/><use href="#a"/></g>)x",
        R"x(<g id="a"><use href="#b"/></g><g id="b"><use href="#a"/></g>)x",
        R"x(<clipPath id="c"><use href="#u"/></clipPath><use id="u" href="#u"
              clip-path="url(#c)"/>)x",
        R"x(<mask id="m"><g mask="url(#n)"><rect width="1" height="1"/></g></mask>
            <mask id="n"><g mask="url(#m)"><rect width="1" height="1"/></g></mask>
            <rect width="8" height="8" mask="url(#m)"/>)x",
        R"x(<clipPath id="c"><rect width="1" height="1" clip-path="url(#d)"/></clipPath>
            <clipPath id="d"><rect width="1" height="1" clip-path="url(#c)"/></clipPath>
            <rect width="8" height="8" clip-path="url(#c)"/>)x",
        R"x(<linearGradient id="a" href="#b"/><linearGradient id="b" href="#a"/>
            <rect width="8" height="8" fill="url(#a)"/>)x",
        R"x(<svg id="a"><use href="#a"/></svg>)x",
        R"x(<marker id="a" overflow="visible"><path d="M0 0h1" marker-end="url(#b)"/></marker>
            <marker id="b" overflow="visible"><path d="M0 0h1" marker-end="url(#a)"/></marker>
            <g opacity="0.5"><path d="M0 0h1" marker="url(#a)" marker-end="url(#a)"/></g>)x",
        R"x(<symbol id="a"><use href="#b"/></symbol><symbol id="b"><use href="#a"/></symbol>
            <use href="#a"/>)x"}) {
    CAPTURE(content);
    CHECK(ErrorOf(content) == "");
  }
}

TEST_CASE("Too much nesting is refused") {
  // Each <use> goes on to the next, two levels at a time.
  const auto chain = [](int length) {
    std::string content = R"x(<defs><rect id="e0" width="1" height="1"/>)x";
    for (int i = 1; i <= length; ++i) {
      content += std::format(R"x(<use id="e{}" href="#e{}"/>)x", i, i - 1);
    }
    return content + std::format(R"x(</defs><use href="#e{}"/>)x", length);
  };
  CHECK(ErrorOf(chain(kMaxSvgNesting - 8)) == "");
  CHECK(ErrorOf(chain(kMaxSvgNesting + 8)) == "SVG: the drawing is nested too deeply");
  // A document may be as deep as it can be.
  constexpr int kDeep = kMaxSvgNesting - 2;
  CHECK(ErrorOf(Repeat("<g opacity=\"0.9\">", kDeep) + R"x(<rect width="1" height="1"/>)x" +
                Repeat("</g>", kDeep)) == "");
  std::string clips;
  for (int i = 0; i < 2 * kMaxSvgNesting; ++i) {
    clips += std::format(R"x(<clipPath id="c{}" clip-path="url(#c{})"><rect width="1" height="1"/>
                            </clipPath>)x",
                         i, i + 1);
  }
  CHECK(ErrorOf(clips + R"x(<rect width="8" height="8" clip-path="url(#c0)"/>)x") ==
        "SVG: the drawing is nested too deeply");
}

TEST_CASE("Too many elements are refused") {
  // Ten of ten of ten and so on.
  std::string content = R"x(<defs><g id="l0"><rect width="1" height="1"/></g>)x";
  for (int level = 1; level <= 9; ++level) {
    content += std::format(R"x(<g id="l{}">{}</g>)x", level,
                           Repeat(std::format(R"x(<use href="#l{}"/>)x", level - 1), 10));
  }
  content += R"x(</defs><use href="#l9"/>)x";
  CHECK(ErrorOf(content) == "SVG: the drawing has too many elements");
}

TEST_CASE("Too much work is refused") {
  // A small part of the usual limit, as the tests are built without optimization.
  constexpr uint64_t kWork = kMaxSvgWork / 64;
  const auto refused = [](std::string_view content, uint32_t side = 16) {
    return ErrorOf(content, side, kWork) == "SVG: the drawing takes too long";
  };
  // A large picture filled again and again.
  const std::string fills = Repeat(R"x(<rect width="16" height="16"/>)x", 100);
  CHECK(!refused(fills, 256));
  CHECK(refused(fills, 1024));
  // A long path that many <use> draw, out of sight.
  const std::string uses = Repeat(R"x(<use href="#p"/>)x", 200);
  const std::string path =
    R"x(<defs><path id="p" d="M100 100)x" + Repeat("h1v1", 10000) + R"x("/></defs>)x";
  CHECK(refused(path + uses));
  // Markers of markers, each on a hundred vertices.
  std::string markers = "<defs>";
  for (int i = 0; i < 9; ++i) {
    markers += std::format(R"x(<marker id="m{}" overflow="visible"><path d="M0 0{}"
                               marker-mid="url(#m{})"/></marker>)x",
                           i, Repeat("h1", 100), i + 1);
  }
  CHECK(
    !ErrorOf(markers + R"x(</defs><path d="M0 0h1" marker-end="url(#m0)"/>)x", 16, kWork).empty());
  // Many selectors for many elements.
  std::string sheet = "<style>";
  for (int i = 0; i < 2000; ++i) {
    sheet += std::format(".c{} rect{{fill:red}}", i);
  }
  CHECK(refused(sheet + "</style>" + Repeat(R"x(<rect width="1" height="1"/>)x", 5000)));
  // One selector that looks through all the siblings before.
  CHECK(refused("<style>.a ~ rect{fill:red}</style>" +
                Repeat(R"x(<rect width="1" height="1"/>)x", 10000)));
  CHECK(!refused("<style>.a + rect{fill:red}</style>" +
                 Repeat(R"x(<rect width="1" height="1"/>)x", 10000)));
  // Few comparisons, but many declarations for each element.
  std::string declarations;
  for (const std::string_view property : kSvgPropertyNames) {
    declarations += std::format("{0}:inherit;{0}:inherit!important;", property);
  }
  CHECK(refused("<style>" + Repeat("*,", 20000) + "*{" + declarations + "}</style>" +
                Repeat(R"x(<rect width="1" height="1"/>)x", 100)));
  // Dashes, round joins and a long inherited list of dashes.
  CHECK(refused(Repeat(
    R"x(<path d="M0 8H16" stroke="red" stroke-dasharray="0.0002" stroke-width="3"/>)x", 100)));
  CHECK(refused(Repeat(R"x(<path d="M0 0h9l-9 1h9" stroke="red" stroke-width="1e9"
                           stroke-linejoin="round"/>)x",
                       100)));
  CHECK(refused(R"x(<g stroke="red" stroke-dasharray=")x" + Repeat("1 ", 100000) + "\">" +
                Repeat(R"x(<path d="M0 0h1"/>)x", 100) + "</g>"));
}

TEST_CASE("What is in a document costs once however often it is referred to") {
  constexpr uint64_t kWork = kMaxSvgWork / 16;
  const std::string rects = Repeat(R"x(<rect width="1" height="1" fill="url(#a)"/>)x", 1000);
  // Gradients that take from each other, among many children that are not stops.
  const std::string children = Repeat("<g/>", 20000);
  CHECK(ErrorOf(std::format(R"x(<linearGradient id="a" href="#b">{0}</linearGradient>
                                <linearGradient id="b" href="#a">{0}</linearGradient>{1})x",
                            children, rects),
                16, kWork) == "");
  // Many attributes that say nothing, drawn many times.
  std::string attributes;
  for (int i = 0; i < 100000; ++i) {
    attributes += std::format(" a{}=''", i);
  }
  CHECK(ErrorOf(std::format(R"x(<defs><rect id="r" width="1" height="1"{}/></defs>{})x", attributes,
                            Repeat(R"x(<use href="#r"/>)x", 1000)),
                16, kWork) == "");
}

TEST_CASE("Measuring does not count elements") {
  const std::string shapes = Repeat(R"x(<rect width="1" height="1"/>)x", 130000);
  CHECK(ErrorOf(R"x(<g opacity="0.5">)x" + shapes + "</g>") == "");
  // Nested layers, which would each measure all within them.
  CHECK(ErrorOf(Repeat(R"x(<g opacity="0.9">)x", 100) + Repeat("<g/>", 100000) +
                R"x(<rect width="1" height="1"/>)x" + Repeat("</g>", 100)) == "");
  // A tree of uses, which is measured until there was too much work.
  std::string uses = R"x(<defs><g id="l0"><rect width="1" height="1"/></g>)x";
  for (int level = 1; level <= 9; ++level) {
    uses += std::format(R"x(<g id="l{}">{}</g>)x", level,
                        Repeat(std::format(R"x(<use href="#l{}"/>)x", level - 1), 10));
  }
  uses += R"x(</defs><g opacity="0.5"><use href="#l9"/></g>)x";
  CHECK(ErrorOf(uses, 16, kMaxSvgWork / 64) == "SVG: the drawing takes too long");
}

TEST_CASE("Long references and dashes are counted") {
  constexpr uint64_t kWork = kMaxSvgWork / 64;
  // A url() that all the shapes inherit, and that is compared with a long id for each.
  const std::string id(100000, 'i');
  CHECK(ErrorOf(std::format(R"x(<linearGradient id="{0}"/><g fill="url(#{0})">{1}</g>)x", id,
                            Repeat(R"x(<rect width="1" height="1"/>)x", 100)),
                16, kWork) == "SVG: the drawing takes too long");
  // Languages that a clip path reads again for each <use>.
  CHECK(ErrorOf(std::format(R"x(<defs><rect id="r" systemLanguage="{}"/></defs><clipPath
                                id="c">{}</clipPath><rect width="1" height="1"
                                clip-path="url(#c)"/>)x",
                            std::string(100000, ','), Repeat(R"x(<use href="#r"/>)x", 100)),
                16, kWork) == "SVG: the drawing takes too long");
  // Dashes of no length, of which nothing is drawn.
  CHECK(ErrorOf(Repeat(R"x(<path d="M0 8H1000000" stroke="red" stroke-dasharray="0 1"/>)x", 20), 16,
                kWork) == "SVG: the drawing takes too long");
}

TEST_CASE("Many shapes may share a gradient of many stops") {
  const std::string gradient = R"x(<linearGradient id="g">)x" +
                               Repeat(R"x(<stop offset="0.5" stop-color="red"/>)x", 100) +
                               "</linearGradient>";
  CHECK(ErrorOf(gradient + Repeat(R"x(<rect width="1" height="1" fill="url(#g)"/>)x", 3000)) == "");
}

TEST_CASE("Layers are limited") {
  // Each level holds a layer of the picture, of 16 MiB.
  const auto nested = [](int depth) {
    return Repeat(R"x(<g opacity="0.9">)x", depth) + R"x(<rect width="16" height="16"/>)x" +
           Repeat("</g>", depth);
  };
  CHECK(ErrorOf(nested(8), 2048) == "");
  CHECK(ErrorOf(nested(9), 2048) == "SVG: the layers take too much memory");
}

TEST_CASE("Sizes and coordinates that are huge or odd") {
  CHECK(Draw(R"x(<svg width="1" height="1"/>)x", {kMaxImageSide + 1, 1}).error ==
        "SVG: the picture is too large");
  CHECK(Draw(R"x(<svg width="1" height="1"/>)x", {0, 0}).error == "");
  CHECK(Draw("<svg/>", {4, 4}).error == "SVG has no size");
  CHECK(Draw(R"x(<svg width="1e-300" height="1e300"><rect width="1" height="1"/></svg>)x", {4, 4})
          .error == "");
  for (const std::string_view content :
       {R"x(<rect x="-1e300" y="-1e300" width="1e308" height="1e308"/>)x",
        R"x(<circle cx="1e200" r="1e200" stroke="red" stroke-width="1e300"/>)x",
        R"x(<path d="M-1e308 0L1e308 1e308" stroke="red" stroke-dasharray="1e-300"/>)x",
        R"x(<path d="M0 0H1e9" stroke="red" stroke-dasharray="0.001"/>)x",
        R"x(<g transform="scale(1e300)"><g transform="scale(1e300)">
              <rect width="1" height="1" stroke="red"/></g></g>)x",
        R"x(<g transform="scale(1e-320)"><rect width="1e300" height="1e300"/></g>)x",
        R"x(<svg viewBox="0 0 1e-320 1e-320"><rect width="1" height="1"/></svg>)x",
        R"x(<svg viewBox="1e308 1e308 1e308 1e308"><rect width="1" height="1"/></svg>)x",
        R"x(<linearGradient id="g" x1="-1e308" x2="1e308" gradientUnits="userSpaceOnUse">
              <stop offset="-1e308"/><stop offset="1e308"/></linearGradient>
            <rect width="16" height="16" fill="url(#g)"/>)x",
        R"x(<radialGradient id="g" r="1e308" fx="-1e308" gradientUnits="userSpaceOnUse">
              <stop/><stop offset="1"/></radialGradient>
            <rect width="16" height="16" fill="url(#g)"/>)x",
        R"x(<mask id="m" x="-1e308" width="1e308"/><rect width="9" height="9" mask="url(#m)"/>)x",
        R"x(<path d="M0 0H16" stroke="red" stroke-width="1e9" stroke-linejoin="round"/>)x"}) {
    CAPTURE(content);
    ErrorOf(content);  // Whatever it says, it comes back.
  }
  const std::string stops = Repeat(R"x(<stop offset="0.5"/>)x", 5000);
  CHECK(
    ErrorOf(std::format(
      R"x(<linearGradient id="g">{}</linearGradient><rect width="9" height="9" fill="url(#g)"/>)x",
      stops)) == "");
}

}  // namespace
}  // namespace mimikit
