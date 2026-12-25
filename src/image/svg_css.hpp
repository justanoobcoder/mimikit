#ifndef MIMIKIT_IMAGE_SVG_CSS_HPP_
#define MIMIKIT_IMAGE_SVG_CSS_HPP_

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mimikit {

// The elements that are drawn, or that say how. All others are left out, with what is in them.
enum class SvgKind : uint8_t {
  kCircle,
  kClipPath,
  kDefs,
  kEllipse,
  kGroup,  // Also <a>.
  kLine,
  kLinearGradient,
  kMarker,
  kMask,
  kPath,
  kPolygon,
  kPolyline,
  kRadialGradient,
  kRect,
  kStop,
  kSvg,
  kSwitch,
  kSymbol,
  kUse,
};

struct SvgElementName {
  std::string_view name{};
  SvgKind kind = SvgKind::kGroup;
};

// Type selectors tell apart the names of one kind, so elements are known by an index in this.
inline constexpr std::array<SvgElementName, 20> kSvgElementNames{{
  {"a", SvgKind::kGroup},           {"circle", SvgKind::kCircle},
  {"clipPath", SvgKind::kClipPath}, {"defs", SvgKind::kDefs},
  {"ellipse", SvgKind::kEllipse},   {"g", SvgKind::kGroup},
  {"line", SvgKind::kLine},         {"linearGradient", SvgKind::kLinearGradient},
  {"marker", SvgKind::kMarker},     {"mask", SvgKind::kMask},
  {"path", SvgKind::kPath},         {"polygon", SvgKind::kPolygon},
  {"polyline", SvgKind::kPolyline}, {"radialGradient", SvgKind::kRadialGradient},
  {"rect", SvgKind::kRect},         {"stop", SvgKind::kStop},
  {"svg", SvgKind::kSvg},           {"switch", SvgKind::kSwitch},
  {"symbol", SvgKind::kSymbol},     {"use", SvgKind::kUse},
}};

// Returns the index of a name in kSvgElementNames, or its size for an unknown one.
size_t FindSvgElementName(std::string_view name);

// The properties that can be set by attributes and by CSS.
enum class SvgProperty : uint8_t {
  kClipPath,
  kClipRule,
  kColor,
  kDisplay,
  kFill,
  kFillOpacity,
  kFillRule,
  kMarkerEnd,
  kMarkerMid,
  kMarkerStart,
  kMask,
  kMaskType,
  kOpacity,
  kOverflow,
  kPaintOrder,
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
inline constexpr size_t kSvgProperties = 26;

// The names of the properties, in the order of SvgProperty.
inline constexpr std::array<std::string_view, kSvgProperties> kSvgPropertyNames{
  "clip-path",
  "clip-rule",
  "color",
  "display",
  "fill",
  "fill-opacity",
  "fill-rule",
  "marker-end",
  "marker-mid",
  "marker-start",
  "mask",
  "mask-type",
  "opacity",
  "overflow",
  "paint-order",
  "stop-color",
  "stop-opacity",
  "stroke",
  "stroke-dasharray",
  "stroke-dashoffset",
  "stroke-linecap",
  "stroke-linejoin",
  "stroke-miterlimit",
  "stroke-opacity",
  "stroke-width",
  "visibility",
};

// What is declared for one element, by property: a value without space around it, or an empty one.
class SvgDeclarations {
 public:
  std::string_view& operator[](SvgProperty property) {
    return values_[static_cast<size_t>(property)];
  }
  std::string_view operator[](SvgProperty property) const {
    return values_[static_cast<size_t>(property)];
  }

  // Sets all that `over` declares.
  void Overlay(const SvgDeclarations& over);

 private:
  std::array<std::string_view, kSvgProperties> values_{};
};

// Declarations of CSS, those with "!important" apart, as they win over others that come later.
struct SvgCascade {
  SvgDeclarations normal{};
  SvgDeclarations important{};
};

// Replaces each comment with a space, so that nothing else has to know of them.
void StripSvgCssComments(std::string& css);

// Reads what is between the braces of a rule, or a `style` attribute, both without comments. Each
// declaration with a valid value replaces one of the same property in `cascade`, which keeps views
// into `block`.
void ReadSvgDeclarations(std::string_view block, SvgCascade& cascade);

struct SvgAttribute {
  std::string_view name{};  // Without a prefix, so "href" for "xlink:href".
  std::string_view value{};
};

// Returns the attribute of that name, or null. They are sorted by name.
const SvgAttribute* FindSvgAttribute(std::span<const SvgAttribute> attributes,
                                     std::string_view name);

// What selectors can ask of an element. Names that no selector has are left out. Elements that are
// not read are no subjects, but still count as siblings.
struct SvgCssSubject {
  size_t parent = SIZE_MAX;    // SIZE_MAX for the root.
  size_t previous = SIZE_MAX;  // The nearest sibling before that is a subject.
  size_t position = 0;         // How many siblings before are subjects.
  bool adjacent = false;       // Whether `previous` is right before.
  bool first = false;          // Among all its siblings.
  bool last = false;
  size_t name = 0;  // In kSvgElementNames.
  std::span<const SvgAttribute> attributes{};
  uint32_t id = 0;                  // 0 for none.
  std::vector<uint32_t> classes{};  // Sorted, without duplicates.
};

// A document with more selectors is refused, as each takes memory and is compared with every
// element.
inline constexpr size_t kMaxSvgSelectors = 100000;

// The rules of the style sheets of a document.
class SvgStyleSheet {
 public:
  // Reads a sheet without comments, which must outlive this. Stops at kMaxSvgSelectors.
  void Add(std::string_view css);
  // Puts the selectors in the order in which they apply. Call once, after the last Add.
  void Finish();

  // Returns what a subject has for an `id` and a `class` attribute, once all sheets are added.
  uint32_t Id(std::string_view id) const;
  std::vector<uint32_t> Classes(std::string_view class_list) const;

  // Adds to `cascade` what the rules that match `subjects[element]` declare.
  void Apply(std::span<const SvgCssSubject> subjects, size_t element, SvgCascade& cascade) const;

  size_t selector_count() const { return selectors_.size(); }
  // Whether there were more than kMaxSvgSelectors.
  bool overflowed() const { return overflowed_; }
  // The most that Apply does: what is compared with the element and each of its ancestors, what is
  // compared with each sibling before one of those as well, and the declarations that are written.
  uint64_t compare_cost() const { return compare_cost_; }
  uint64_t sibling_cost() const { return sibling_cost_; }
  uint64_t declaration_cost() const { return declaration_cost_; }

 private:
  struct Declaration {
    SvgProperty property = SvgProperty::kColor;
    bool important = false;
    std::string_view value{};
  };
  // A part of one of the vectors below.
  struct Range {
    size_t begin = 0;
    size_t end = 0;
  };
  // What is between two compounds: a space, '>', '+' or '~'.
  enum class Combinator : uint8_t { kDescendant, kChild, kNext, kLater };
  // What a selector asks of an attribute: to be there, or the value by '=', '^=', '$=' or '|='.
  struct AttributeTest {
    enum class Kind : uint8_t { kThere, kEqual, kPrefix, kSuffix, kDash };

    std::string_view name{};
    Kind kind = Kind::kThere;
    std::string_view value{};
  };
  // A part of a selector without combinators, such as "path.a#b".
  struct Compound {
    size_t name = 0;                                  // In kSvgElementNames, or its size for any.
    Combinator combinator = Combinator::kDescendant;  // From the compound before, if there is one.
    uint32_t id = 0;                                  // 0 for none.
    Range classes{};                                  // In classes_, sorted, without duplicates.
    Range tests{};                                    // In tests_.
    bool root = false;                                // ":root".
    bool first = false;                               // ":first-child".
    bool last = false;                                // ":last-child".
  };
  struct Selector {
    Range compounds{};     // In compounds_, from left to right.
    Range declarations{};  // In declarations_, shared by the selectors of a rule.
    uint64_t specificity = 0;
  };

  uint32_t Intern(std::string_view name);
  // Appends to compounds_. False, with nothing to keep, if the selector is not supported.
  bool ParseSelector(std::string_view text, uint64_t& specificity);
  bool ParseCompound(std::string_view& text, Compound& compound, uint64_t& specificity);
  // Takes one class, id, pseudo-class or test of an attribute. False if it is not supported.
  bool ParseSimple(std::string_view& text, Compound& compound, uint64_t& specificity);
  // Takes a test after its '['.
  bool ParseAttributeTest(std::string_view& text);
  // Counts what a new selector, whose compounds are the last from `first` on, costs to match.
  void AddCost(size_t first);
  Range AddDeclarations(std::string_view block);

  bool Matches(const Selector& selector, std::span<const SvgCssSubject> subjects,
               size_t element) const;
  // Matches compounds without a space between them, the last of them at `element`. Returns the
  // element of the first, or SIZE_MAX.
  size_t MatchGroup(const Range& group, std::span<const SvgCssSubject> subjects,
                    size_t element) const;
  // The same for compounds with only '+' between them.
  size_t MatchRun(const Range& run, std::span<const SvgCssSubject> subjects, size_t element) const;
  bool MatchesCompound(const Compound& compound, const SvgCssSubject& subject) const;
  static bool Fits(AttributeTest::Kind kind, std::string_view value, std::string_view wanted);

  std::map<std::string_view, uint32_t> names_;  // Ids and classes of the selectors.
  std::vector<Selector> selectors_;
  std::vector<Compound> compounds_;
  std::vector<uint32_t> classes_;
  std::vector<AttributeTest> tests_;
  std::vector<Declaration> declarations_;
  uint64_t compare_cost_ = 0;
  uint64_t sibling_cost_ = 0;
  uint64_t declaration_cost_ = 0;
  bool overflowed_ = false;
};

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_CSS_HPP_
