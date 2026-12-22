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
    : password_(password), cursor_(cursor) {
  if (password_) {
    document_boundaries_ = GraphemeBoundaries(document);
    preedit_boundaries_ = GraphemeBoundaries(preedit);
    text_ = Dots(document_boundaries_.size() - 1);
    preedit_begin_ = DotsBefore(document_boundaries_, cursor) * kDot.size();
    const std::string dots = Dots(preedit_boundaries_.size() - 1);
    preedit_size_ = dots.size();
    text_.insert(preedit_begin_, dots);
  } else {
    text_ = document;
    preedit_begin_ = cursor;
    preedit_size_ = preedit.size();
    text_.insert(preedit_begin_, preedit);
  }
}

size_t DisplayText::FromDocument(size_t offset) const {
  const size_t shown = password_ ? DotsBefore(document_boundaries_, offset) * kDot.size() : offset;
  return shown > preedit_begin_ ? shown + preedit_size_ : shown;
}

size_t DisplayText::FromPreedit(size_t offset) const {
  return preedit_begin_ +
         (password_ ? DotsBefore(preedit_boundaries_, offset) * kDot.size() : offset);
}

size_t DisplayText::ToDocument(size_t offset) const {
  if (offset > preedit_begin_) {
    if (offset < preedit_begin_ + preedit_size_) {
      return cursor_;
    }
    offset -= preedit_size_;
  }
  if (!password_) {
    return offset;
  }
  return document_boundaries_[std::min(offset / kDot.size(), document_boundaries_.size() - 1)];
}

}  // namespace mimikit
