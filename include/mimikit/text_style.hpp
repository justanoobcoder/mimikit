#ifndef MIMIKIT_TEXT_STYLE_HPP_
#define MIMIKIT_TEXT_STYLE_HPP_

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

}  // namespace mimikit

#endif  // MIMIKIT_TEXT_STYLE_HPP_
