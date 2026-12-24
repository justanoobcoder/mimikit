#ifndef MIMIKIT_IMAGE_SVG_STYLES_HPP_
#define MIMIKIT_IMAGE_SVG_STYLES_HPP_

#include <string>
#include <string_view>
#include <vector>

namespace mimikit {

// The parts of CSS that GuardSvg needs, read the way lunasvg reads them. All errs towards more:
// what lunasvg takes is taken here too, but not the other way around.

// What an element points to, by how lunasvg draws it.
enum class SvgReferenceKind {
  kOther,  // Such as a <use>: once.
  kClip,   // A clip path: once.
  kMask,   // A mask: once.
  // The markers, which lunasvg inherits.
  kMarker,     // At one end of a shape: once for each shape.
  kMarkerMid,  // At each vertex between the ends.
};

struct SvgReference {
  std::string id{};
  SvgReferenceKind kind = SvgReferenceKind::kOther;
};

// Adds what the url() functions in `value` point to.
void AddSvgUrls(std::string_view value, SvgReferenceKind kind,
                std::vector<SvgReference>& references);

// What matters of the properties that an element or a style rule sets.
struct SvgStyle {
  std::vector<SvgReference> references{};
  bool translucent = false;  // Whether it sets an `opacity` below 1.
};

// Whether lunasvg may take the value of an `opacity` for one below 1.
bool IsSvgTranslucent(std::string_view value);

// Adds what matters of the declarations in `css`: a `style` attribute, or the block of a style
// rule. `value_ends` are the characters that end the value of a declaration there.
void AddSvgDeclarations(std::string_view css, std::string_view value_ends, SvgStyle& style);

// The last compound of a selector, such as `rect.a` of `g > rect.a:first-child`. An empty part
// matches every element. The views point into the style sheet.
struct SvgSelector {
  std::string_view tag{};
  std::string_view id{};
  std::vector<std::string_view> classes{};
};

// A rule of a style sheet that matters. It may apply to each element that one of its selectors
// matches.
struct SvgStyleRule {
  std::vector<SvgSelector> selectors{};
  SvgStyle style{};
};

// Returns the rules of `css`, which has no comments, that matter.
std::vector<SvgStyleRule> ParseSvgStyleSheet(std::string_view css);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_STYLES_HPP_
