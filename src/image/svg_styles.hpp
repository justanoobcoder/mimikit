#ifndef MIMIKIT_IMAGE_SVG_STYLES_HPP_
#define MIMIKIT_IMAGE_SVG_STYLES_HPP_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mimikit {

// What GuardSvg needs of styles, read the way lunasvg 3.5.0 reads them. The parsers here follow
// those of its svgparser.cpp branch by branch; keep them that way. What they cannot be sure to read
// the same is refused.

// The elements that lunasvg knows. It skips all others, with what is in them.
enum class SvgTag {
  kUnknown,
  kCircle,
  kClipPath,
  kDefs,
  kEllipse,
  kG,
  kImage,
  kLine,
  kLinearGradient,
  kMarker,
  kMask,
  kPath,
  kPattern,
  kPolygon,
  kPolyline,
  kRadialGradient,
  kRect,
  kStop,
  kStyle,
  kSvg,
  kSymbol,
  kText,
  kTspan,
  kUse,
};

// Returns the element that lunasvg takes `name` for.
SvgTag SvgTagOf(std::string_view name);

// What lunasvg takes for space.
inline constexpr std::string_view kSpace = " \t\r\n";

// The next two take from the start of `text` as the functions of lunasvg's svgparserutils.h do.

// Returns whether something is left.
bool SkipSpaces(std::string_view& text);
bool Skip(std::string_view& text, std::string_view wanted);

// What an element points to, by how lunasvg draws it.
enum class SvgReferenceKind {
  kUse,       // The `href` of a <use>: a copy.
  kGradient,  // The `href` of a gradient: one that it takes what it lacks from.
  kClip,      // A clip path: once.
  kMask,      // A mask: once.
  // The paints and markers, which lunasvg inherits.
  kPaint,      // A `fill` or `stroke`: a gradient, walked for each shape.
  kMarker,     // At one end of a shape: once for each shape.
  kMarkerMid,  // At each vertex between the ends.
};

struct SvgReference {
  std::string id{};
  SvgReferenceKind kind = SvgReferenceKind::kUse;
};

// Adds what the url() functions in `value` point to.
void AddSvgUrls(std::string_view value, SvgReferenceKind kind,
                std::vector<SvgReference>& references);

// At least how many vertices the path or points in `data` have: one for each run of digits and each
// command.
size_t CountSvgNumbers(std::string_view data);

// How much memory lunasvg takes for a value, as measured: so much for each, and one byte for each
// character, more for a list of dashes. The path and points, which it parses, take
// more for each number or command, and at most so much for each character.
inline constexpr size_t kSvgBytesPerValue = 64;
inline constexpr size_t kSvgBytesPerNumber = 16;
inline constexpr size_t kSvgBytesPerPathChar = 8;
inline constexpr size_t kSvgBytesPerDashChar = 4;

// What matters of the properties that an element or a style rule sets.
struct SvgStyle {
  std::vector<SvgReference> references{};
  bool translucent = false;  // Whether it sets an `opacity` below 1.
  size_t bytes = 0;          // What lunasvg takes for each element that has these values.
  // What it takes again within such an element: a list of dashes for each element, which its shapes
  // keep, and other strings that are inherited once for each level of nesting, while it lays out.
  size_t dash_bytes = 0;
  size_t string_bytes = 0;
};

// Adds what a value of `name` takes to `style`.
void AddSvgValueBytes(std::string_view name, std::string_view value, SvgStyle& style);

// Whether lunasvg may take the value of an `opacity` for one below 1.
bool IsSvgTranslucent(std::string_view value);

// Adds what matters of a `style` attribute, which has no comments.
void AddSvgStyleAttribute(std::string_view css, SvgStyle& style);

// The last compound of a selector, such as `rect.a` of `g > rect.a:first-child`. An empty part
// matches every element. The views point into the style sheet.
struct SvgSelector {
  std::optional<SvgTag> tag{};  // kUnknown matches none.
  std::string_view id{};
  std::vector<std::string_view> classes{};
};

// A rule of a style sheet. It may apply to each element that one of its selectors matches.
struct SvgStyleRule {
  std::vector<SvgSelector> selectors{};
  SvgStyle style{};
};

// Returns the rules of `css`, which has no comments: those up to the first that lunasvg cannot
// read. Returns nothing for a style sheet that it cannot be given: with a pseudo class that it
// never gets through, selectors too deep in one another, or too much to copy for each selector.
std::optional<std::vector<SvgStyleRule>> ParseSvgStyleSheet(std::string_view css);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_STYLES_HPP_
