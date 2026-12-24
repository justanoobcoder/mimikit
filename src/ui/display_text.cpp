#include "ui/display_text.hpp"

#include <algorithm>
#include <iterator>

#include "text/unicode.hpp"

namespace mimikit {
namespace {

constexpr std::string_view kDot = "\u2022";

// The number of dots before the cluster that has `offset`.
size_t DotsBefore(const std::vector<size_t>& boundaries, size_t offset) {
  return static_cast<size_t>(
    std::distance(boundaries.begin(), std::ranges::upper_bound(boundaries, offset)) - 1);
}

std::string Dots(size_t count) {
  std::string dots;
  dots.reserve(count * kDot.size());
  for (size_t i = 0; i < count; ++i) {
    dots += kDot;
  }
  return dots;
}

}  // namespace

DisplayText::DisplayText(std::string_view document, size_t cursor, std::string_view preedit,
                         bool password)
    : password_(password) {
  if (password_) {
    document_boundaries_ = GraphemeBoundaries(document);
    preedit_boundaries_ = GraphemeBoundaries(preedit);
    text_ = Dots(document_boundaries_.size() - 1);
    preedit_begin_ = DotsBefore(document_boundaries_, cursor) * kDot.size();
    text_.insert(preedit_begin_, Dots(preedit_boundaries_.size() - 1));
  } else {
    text_ = document;
    preedit_begin_ = cursor;
    text_.insert(preedit_begin_, preedit);
    preedit_size_ = preedit.size();
  }
}

size_t DisplayText::FromDocument(size_t offset) const {
  if (password_) {
    return DotsBefore(document_boundaries_, offset) * kDot.size();
  }
  return offset < preedit_begin_ ? offset : offset + preedit_size_;
}

size_t DisplayText::FromPreedit(size_t offset) const {
  return preedit_begin_ +
         (password_ ? DotsBefore(preedit_boundaries_, offset) * kDot.size() : offset);
}

size_t DisplayText::Caret(const TextEditor& editor) const {
  if (editor.preedit().empty()) {
    return FromDocument(editor.selection().cursor);
  }
  const auto& cursor = editor.preedit_cursor();
  return FromPreedit(cursor ? cursor->begin : editor.preedit().size());
}

size_t DisplayText::ToDocument(size_t offset) const {
  if (password_) {
    return document_boundaries_[offset / kDot.size()];
  }
  return offset <= preedit_begin_
           ? offset
           : std::max(offset, preedit_begin_ + preedit_size_) - preedit_size_;
}

TextRange DisplayText::ShownRange(TextRange range) const {
  return {.begin = FromDocument(range.begin),
          .end = range.end == preedit_begin_ ? range.end : FromDocument(range.end)};
}

}  // namespace mimikit
