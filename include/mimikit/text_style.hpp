#ifndef MIMIKIT_TEXT_STYLE_HPP_
#define MIMIKIT_TEXT_STYLE_HPP_

#include <cstddef>
#include <cstdint>

namespace mimikit {

// How high a line of text is, whatever its letters need. They are in the middle of it, and those of
// lines that are too low reach into each other.
struct LineHeight {
  // Returns `factor` times the size of the largest letters on the line.
  static constexpr LineHeight Times(float factor) { return {.factor = factor}; }
  // Returns the same height for each line.
  static constexpr LineHeight Pixels(float pixels) { return {.pixels = pixels}; }

  // The height is the sum of both.
  float factor = 0;
  float pixels = 0;

  bool operator==(const LineHeight&) const = default;
};

// Where the lines of a text break that is wider than its place. A newline always starts a new line.
enum class TextWrap : uint8_t {
  kAnywhere,  // Between words, and inside a word that is wider than the text.
  kWords,     // Between words only. A word that is wider runs over the edge.
  kNone,      // Nowhere, so that a line may run over the edge.
};

// Which way a paragraph reads, which decides where its lines start and how parts of the other
// direction, and the punctuation between them, are put together.
enum class TextDirection : uint8_t {
  kAuto,  // That of its first letter that has one, for each paragraph.
  kLeftToRight,
  kRightToLeft,
};

// What is selected in a text, as offsets in bytes of UTF-8: what is between the two, in either
// order, or nothing if they are equal.
struct TextSelection {
  size_t cursor = 0;  // Where text goes in, and what moves with Shift held.
  size_t anchor = 0;

  bool operator==(const TextSelection&) const = default;
};

}  // namespace mimikit

#endif  // MIMIKIT_TEXT_STYLE_HPP_
