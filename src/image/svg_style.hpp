#ifndef MIMIKIT_IMAGE_SVG_STYLE_HPP_
#define MIMIKIT_IMAGE_SVG_STYLE_HPP_

// The computed style of an element of an SVG, and the readers of the values that only the renderer
// needs.

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "image/svg_css.hpp"
#include "image/svg_path.hpp"
#include "image/svg_raster.hpp"
#include "image/svg_values.hpp"

namespace mimikit {

// What `fill`, `stroke` or `stop-color` say.
struct SvgPaint {
  enum class Kind : uint8_t { kNone, kColor, kCurrentColor };

  // With a url(), the two below are what to paint if it leads to no paint server.
  Kind kind = Kind::kNone;
  SvgColor color{};
  std::optional<std::string_view> url{};  // The id that it refers to.
};

// The parts of a shape, painted one over the other.
enum class SvgPaintStep : uint8_t { kFill, kStroke, kMarkers };

struct SvgStyle {
  // Inherited.
  SvgPaint fill{.kind = SvgPaint::Kind::kColor};
  SvgPaint stroke{};
  SvgColor color{};
  double fill_opacity = 1;
  double stroke_opacity = 1;
  SvgLength stroke_width{.value = 1};
  SvgLength dash_offset{};
  std::string_view dasharray{};  // A valid list, or empty for a solid line.
  double miter_limit = 4;
  SvgCap cap = SvgCap::kButt;
  SvgJoin join = SvgJoin::kMiter;
  SvgFillRule fill_rule = SvgFillRule::kNonZero;
  SvgFillRule clip_rule = SvgFillRule::kNonZero;
  bool visible = true;
  std::array<SvgPaintStep, 3> paint_order{SvgPaintStep::kFill, SvgPaintStep::kStroke,
                                          SvgPaintStep::kMarkers};
  std::optional<std::string_view> marker_start{};  // The id of its url().
  std::optional<std::string_view> marker_mid{};
  std::optional<std::string_view> marker_end{};
  // Not inherited.
  bool shown = true;  // Whether `display` is not "none".
  bool mask_alpha = false;
  bool overflow_visible = false;  // Whether a nested <svg> or a <symbol> does not cut.
  double opacity = 1;
  double stop_opacity = 1;
  SvgPaint stop_color{.kind = SvgPaint::Kind::kColor};
  std::optional<std::string_view> clip_path{};  // As for the markers.
  std::optional<std::string_view> mask{};
};

// Returns whether a property can have this value, which has no space around it.
bool IsValidSvgValue(SvgProperty property, std::string_view value);

// Returns the style of an element from that of its parent and what is declared for it. A value that
// is not valid counts as not declared. Views into the declarations are kept.
SvgStyle ComputeSvgStyle(const SvgStyle& parent, const SvgDeclarations& declared);

// Reads a number, or a percentage as its hundredth.
std::optional<double> ParseSvgFraction(std::string_view text);

// Reads a list of lengths that are not negative. Returns nothing for any mistake.
std::optional<std::vector<SvgLength>> ParseSvgDasharray(std::string_view text);

// Reads a `transform` list. One with a mistake is the identity.
SvgMatrix ParseSvgTransform(std::string_view text);

// Reads a `viewBox`. A negative size is a mistake, one of 0 is not.
std::optional<SvgRect> ParseSvgViewBox(std::string_view text);

// Returns the matrix that puts `view_box`, whose sides are positive, into `viewport` as
// `preserve_aspect_ratio` says.
SvgMatrix SvgViewBoxMatrix(const SvgRect& view_box, const SvgRect& viewport,
                           std::string_view preserve_aspect_ratio);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_STYLE_HPP_
