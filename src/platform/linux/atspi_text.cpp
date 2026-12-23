#include "platform/linux/atspi_text.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/text_input.hpp"
#include "text/unicode.hpp"

namespace mimikit {
namespace {

bool IsContinuation(char c) { return (static_cast<unsigned char>(c) & 0xC0U) == 0x80; }

// Returns the paragraph around `offset`, with the newline that ends it.
TextRange ParagraphAt(std::string_view text, size_t offset) {
  const size_t before = offset == 0 ? std::string_view::npos : text.rfind('\n', offset - 1);
  const size_t newline = text.find('\n', offset);
  return {.begin = before == std::string_view::npos ? 0 : before + 1,
          .end = newline == std::string_view::npos ? text.size() : newline + 1};
}

// Returns a part of the paragraph around `offset` that is enough to find the word there, if that is
// no longer than a few thousand bytes.
TextRange NearbyOf(std::string_view text, size_t offset) {
  constexpr size_t kNear = 4096;
  TextRange near = ParagraphAt(text, offset);
  if (offset - near.begin > kNear) {
    const size_t from = offset - kNear;
    const size_t space = text.find(' ', from);
    near.begin = space < offset ? space + 1 : FloorCodePoint(text, from);
  }
  if (near.end - offset > kNear) {
    near.end = FloorCodePoint(text, offset + kNear);
  }
  return near;
}

TextRange CharacterAt(std::string_view text, size_t offset) {
  const TextRange near = NearbyOf(text, offset);
  const std::vector<size_t> bounds =
    GraphemeBoundaries(text.substr(near.begin, near.end - near.begin));
  const auto after = std::ranges::upper_bound(bounds, offset - near.begin);
  if (after == bounds.begin() || after == bounds.end()) {
    return {.begin = offset, .end = offset};
  }
  return {.begin = near.begin + *(after - 1), .end = near.begin + *after};
}

TextRange WordAt(std::string_view text, size_t offset) {
  const TextRange near = NearbyOf(text, offset);
  TextRange word = near;
  for (const WordSegment& segment : WordSegments(text.substr(near.begin, near.end - near.begin))) {
    if (!segment.is_word) {
      continue;
    }
    const size_t begin = near.begin + segment.begin;
    if (begin > offset) {
      word.end = begin;
      break;
    }
    word.begin = begin;
  }
  return word;
}

// A sentence ends where a space follows its punctuation, or with the paragraph. It takes the dot of
// "Dr. No" for an end too.
TextRange SentenceAt(std::string_view text, size_t offset) {
  constexpr std::string_view kEnds = ".!?";
  constexpr std::string_view kClosing = ".!?\"')]";
  constexpr std::string_view kSpaces = " \t\r\n";
  TextRange sentence = ParagraphAt(text, offset);
  const std::string_view paragraph = text.substr(0, sentence.end);
  size_t place = paragraph.find_first_of(kEnds, sentence.begin);
  while (place != std::string_view::npos) {
    const size_t closed = std::min(paragraph.find_first_not_of(kClosing, place), paragraph.size());
    const size_t next = std::min(paragraph.find_first_not_of(kSpaces, closed), paragraph.size());
    if (next > closed && next < paragraph.size()) {
      if (next > offset) {
        sentence.end = next;
        break;
      }
      sentence.begin = next;
    }
    place = paragraph.find_first_of(kEnds, next);
  }
  return sentence;
}

}  // namespace

void MakeValid(std::string& text) {
  const auto is_plain = [](char c) { return c != '\0' && static_cast<unsigned char>(c) < 0x80; };
  if (std::ranges::all_of(text, is_plain)) {
    return;
  }
  const DecodedText decoded = DecodeUtf8(text);
  std::string valid;
  valid.reserve(text.size());
  for (size_t i = 0; i < decoded.code_points.size(); ++i) {
    const char32_t c = decoded.code_points[i];
    if (c == 0 || c == 0xFFFD || (c >= 0xFDD0 && c <= 0xFDEF) || (c & 0xFFFEU) == 0xFFFE) {
      valid += "\uFFFD";
    } else {
      valid.append(text, decoded.offsets[i], decoded.offsets[i + 1] - decoded.offsets[i]);
    }
  }
  text = std::move(valid);
}

size_t CountCharacters(std::string_view text) {
  return text.size() - static_cast<size_t>(std::ranges::count_if(text, &IsContinuation));
}

std::optional<size_t> OffsetOfCharacter(std::string_view text, int32_t character) {
  if (character < 0) {
    return std::nullopt;
  }
  for (size_t offset = 0; offset < text.size(); ++offset) {
    if (!IsContinuation(text[offset]) && character-- == 0) {
      return offset;
    }
  }
  return character == 0 ? std::optional(text.size()) : std::nullopt;
}

TextRange PieceAt(std::string_view text, size_t offset, AtspiGranularity granularity) {
  switch (granularity) {
    case AtspiGranularity::kCharacter:
      return CharacterAt(text, offset);
    case AtspiGranularity::kWord:
      return WordAt(text, offset);
    case AtspiGranularity::kSentence:
      return SentenceAt(text, offset);
    case AtspiGranularity::kLine:
    case AtspiGranularity::kParagraph:
      break;
  }
  return ParagraphAt(text, offset);
}

}  // namespace mimikit
