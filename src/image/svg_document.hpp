#ifndef MIMIKIT_IMAGE_SVG_DOCUMENT_HPP_
#define MIMIKIT_IMAGE_SVG_DOCUMENT_HPP_

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "mimikit/error.hpp"

namespace mimikit {

// The elements that are drawn, or that say how. All others are left out, with what is in them.
enum class SvgKind : uint8_t {
  kCircle,
  kClipPath,
  kDefs,
  kEllipse,
  kGroup,  // Also <a> and <switch>.
  kLine,
  kLinearGradient,
  kMask,
  kPath,
  kPolygon,
  kPolyline,
  kRadialGradient,
  kRect,
  kStop,
  kSvg,
  kSymbol,
  kUse,
};

// The properties that can be set by attributes and by CSS.
enum class SvgProperty : uint8_t {
  kClipPath,
  kClipRule,
  kColor,
  kDisplay,
  kFill,
  kFillOpacity,
  kFillRule,
  kMask,
  kMaskType,
  kOpacity,
  kStopColor,
  kStopOpacity,
  kStroke,
  kStrokeDasharray,
  kStrokeDashoffset,
  kStrokeLinecap,
  kStrokeLinejoin,
  kStrokeMiterlimit,
  kStrokeOpacity,
  kStrokeWidth,
  kVisibility,
};
inline constexpr size_t kSvgProperties = 21;

// What is declared for one element, by property: a value without space around it, or an empty one.
class SvgDeclarations {
 public:
  std::string_view& operator[](SvgProperty property) {
    return values_[static_cast<size_t>(property)];
  }
  std::string_view operator[](SvgProperty property) const {
    return values_[static_cast<size_t>(property)];
  }

 private:
  std::array<std::string_view, kSvgProperties> values_{};
};

struct SvgAttribute {
  std::string_view name{};  // Without a prefix, so "href" for "xlink:href".
  std::string_view value{};
};

struct SvgElement {
  static constexpr size_t kNone = SIZE_MAX;

  SvgKind kind = SvgKind::kGroup;
  // Indices of elements.
  size_t parent = kNone;
  size_t first_child = kNone;
  size_t next_sibling = kNone;
  std::vector<SvgAttribute> attributes{};

  // Returns an empty value if there is none.
  std::string_view Attribute(std::string_view name) const;
};

// Limits for an untrusted document. A larger one is refused.
inline constexpr size_t kMaxSvgFileElements = 250000;
inline constexpr size_t kMaxSvgFileDepth = 256;

// The elements of an SVG and its style sheet. Follows no reference and opens no file.
class SvgDocument {
 public:
  // Reads `svg`, which must outlive the document, as the document keeps views into it. An SVG that
  // is not well formed is an Error. Time and memory are linear in its length.
  static std::expected<SvgDocument, Error> Parse(std::string_view svg);

  // In the order of the document. The first is the root, a kSvg.
  std::span<const SvgElement> elements() const { return elements_; }

  // Returns the index of the first element with this id, if it is not empty.
  std::optional<size_t> Find(std::string_view id) const;

  // Returns what is declared for an element, without what it inherits: by its attributes, by the
  // rules of the style sheet that match it, and by its `style`, each over the ones before, and
  // "!important" over all. Looks through the whole style sheet.
  SvgDeclarations Declared(size_t element) const;

  // How many selectors Declared compares, for a limit on the work.
  size_t selector_count() const { return selectors_.size(); }

 private:
  // The implementation adds its members and helpers here.
  std::vector<SvgElement> elements_;
};

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_DOCUMENT_HPP_
