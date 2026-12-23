#include "ui/type_ahead.hpp"

#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "text/unicode.hpp"

namespace mimikit {
namespace {

constexpr std::chrono::seconds kTimeout{1};

}  // namespace

bool TypeAhead::Takes(std::string_view text, TimePoint now) const {
  return !text.empty() && (text != " " || !Expired(now));
}

std::optional<size_t> TypeAhead::Type(std::string_view text, TimePoint now, size_t count,
                                      const std::function<std::string(size_t)>& text_of,
                                      std::optional<size_t> current) {
  if (Expired(now)) {
    typed_.clear();
  }
  const std::u32string letter = FoldForSearch(text);
  const bool first = typed_.empty();
  if (first) {
    letter_ = letter;
  }
  repeated_ = first || (repeated_ && letter == letter_);
  typed_ += text;
  last_ = now;

  // Folded as a whole, as a mark typed on its own belongs to the letter before it.
  const std::u32string prefix = FoldForSearch(typed_);
  if (prefix.empty()) {
    typed_.clear();
    return std::nullopt;
  }
  const auto find = [&](std::u32string_view wanted, size_t start) -> std::optional<size_t> {
    for (size_t i = 0; i < count; ++i) {
      const size_t index = (start + i) % count;
      if (StartsWithFolded(text_of(index), wanted)) {
        return index;
      }
    }
    return std::nullopt;
  };
  const size_t here = current.value_or(0);
  const size_t next = current ? *current + 1 : 0;
  if (!repeated_) {
    return find(prefix, here);
  }
  if (first) {
    const std::optional<size_t> found = find(letter_, next);
    if (!found) {
      typed_.clear();
    }
    return found;
  }
  const std::optional<size_t> whole = find(prefix, here);
  return whole ? whole : find(letter_, next);
}

bool TypeAhead::Expired(TimePoint now) const { return typed_.empty() || now - last_ > kTimeout; }

}  // namespace mimikit
