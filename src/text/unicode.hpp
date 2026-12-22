#ifndef MIMIKIT_TEXT_UNICODE_HPP_
#define MIMIKIT_TEXT_UNICODE_HPP_

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace mimikit {

// Text as code points, remembering where each came from.
struct DecodedText {
  std::u32string code_points{};
  // The byte offset of each code point in the original text, followed by that of its end.
  std::vector<size_t> offsets{};
};

// Decodes UTF-8. Each invalid sequence becomes one U+FFFD that covers its bytes.
DecodedText DecodeUtf8(std::string_view text);

// Returns where a caret may be: the byte offsets between the grapheme clusters of `text`,
// ascending, with 0 and the size of the text.
std::vector<size_t> GraphemeBoundaries(std::string_view text);

// A piece of a text between two word boundaries (UAX 29), in bytes.
struct WordSegment {
  size_t begin = 0;
  size_t end = 0;
  bool is_word = false;  // Whether it has a letter or a digit, unlike spaces and punctuation.

  bool operator==(const WordSegment&) const = default;
};

// Splits `text` at its word boundaries. The segments cover it in order.
std::vector<WordSegment> WordSegments(std::string_view text);

// Returns whether a grapheme cluster asks to be drawn as a color emoji, from its variation
// selectors and skin tones, or from the default of its first code point.
bool IsEmojiPresentation(std::u32string_view cluster);

// Returns `text` in the form that a search compares: canonically decomposed, so that precomposed
// and decomposed text come out alike, without the diacritics of Latin letters and with "\u0111" as
// "d". Capitals of Latin, Greek and Cyrillic letters are made small. No locale is asked.
std::u32string FoldForSearch(std::string_view text);

// Returns whether `text`, folded like that, starts with `folded`. It reads no further than it takes
// to tell, as a search asks this of every item.
bool StartsWithFolded(std::string_view text, std::u32string_view folded);

// Returns whether `c` is a control character (C0, delete or C1). Fonts have no glyph for these.
bool IsControl(char32_t c);

// Returns whether `c` ends a line wherever it stands.
bool IsNewline(char32_t c);

// Returns whether `offset` is not inside a code point of `text`. True for 0 and past the end, also
// if the text is not valid UTF-8.
bool IsCodePointBoundary(std::string_view text, size_t offset);

// Returns the nearest code point boundary of `text` at or before `offset`.
size_t FloorCodePoint(std::string_view text, size_t offset);

// Returns whether a font that lacks `c` may show nothing for it: HarfBuzz hides these.
bool IsDefaultIgnorable(char32_t c);

// Returns whether a line may hang this character past its end: a space that allows a break.
bool IsBreakingSpace(char32_t c);

}  // namespace mimikit

#endif  // MIMIKIT_TEXT_UNICODE_HPP_
