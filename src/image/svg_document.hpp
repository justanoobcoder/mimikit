#ifndef MIMIKIT_IMAGE_SVG_DOCUMENT_HPP_
#define MIMIKIT_IMAGE_SVG_DOCUMENT_HPP_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "image/svg_css.hpp"
#include "mimikit/error.hpp"

namespace mimikit {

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
  // Those that the renderer reads, sorted by name, each name once. Others are not kept, so that
  // looking at an element costs no more than what is in their values.
  std::vector<SvgAttribute> attributes{};
  uint64_t value_bytes = 0;  // In all their values.
  bool has_stop = false;     // Whether a <stop> is among its children.

  // Returns an empty value if there is none.
  std::string_view Attribute(std::string_view name) const;
};

// Limits for an untrusted document. A larger one is refused.
inline constexpr size_t kMaxSvgFileElements = 250000;
inline constexpr size_t kMaxSvgFileDepth = 256;

// The elements of an SVG and its style sheet. Follows no reference and opens no file.
class SvgDocument {
 public:
  // Not copied, as the views into its own strings would still lead to the original.
  SvgDocument(SvgDocument&&) = default;
  SvgDocument& operator=(SvgDocument&&) = default;
  SvgDocument(const SvgDocument&) = delete;
  SvgDocument& operator=(const SvgDocument&) = delete;
  ~SvgDocument() = default;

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

  size_t selector_count() const { return sheet_.selector_count(); }
  // The most that Declared does with the style sheet, for a limit on the work.
  uint64_t compare_cost() const { return sheet_.compare_cost(); }
  uint64_t declaration_cost() const { return sheet_.declaration_cost(); }

 private:
  SvgDocument() = default;

  std::vector<SvgElement> elements_;
  std::vector<SvgCssSubject> subjects_;  // One for each element.
  // Values that are not as they stand in the SVG. A deque, so that the views into them stay valid.
  std::deque<std::string> strings_;
  std::map<std::string_view, size_t> ids_;
  SvgStyleSheet sheet_;
};

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_DOCUMENT_HPP_
