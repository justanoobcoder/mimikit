#ifndef MIMIKIT_IMAGE_SVG_VALUES_HPP_
#define MIMIKIT_IMAGE_SVG_VALUES_HPP_

#include <cstdint>
#include <optional>
#include <string_view>

namespace mimikit {

// Readers of the values in an SVG. Those named Take... take from the start of `text`, and leave it
// as it was if what they look for is not there.

inline constexpr std::string_view kSvgSpace = " \t\r\n\f";

void SkipSvgSpace(std::string_view& text);

// Returns `text` without the space around it.
std::string_view TrimSvgSpace(std::string_view text);

// Whether `text` is `lower_case`, whatever the case of its ASCII letters.
bool EqualsSvgIgnoringCase(std::string_view text, std::string_view lower_case);

// Takes what is before the next comma, or all if there is none, and returns it trimmed.
std::string_view TakeSvgListItem(std::string_view& text);

// Skips space with at most one comma in it, as between the numbers of a list.
void SkipSvgSeparator(std::string_view& text);

// Takes a number, such as "-.5e3". Never returns NaN or infinity: one that is too large is not a
// number, and one that is too small is 0.
std::optional<double> TakeSvgNumber(std::string_view& text);

struct SvgColor {
  uint8_t r = 0;
  uint8_t g = 0;
  uint8_t b = 0;
  double a = 1;  // From 0 to 1.
};

// Reads a color of CSS: in hex, by rgb() or hsl(), or by name. The space around it does not count.
// "currentColor" and "none" are not colors here.
std::optional<SvgColor> ParseSvgColor(std::string_view text);

struct SvgLength {
  double value = 0;  // In pixels, unless it is a percentage.
  bool percent = false;
};

// Takes a number with its unit, if it has one. A unit that is not known is no length.
std::optional<SvgLength> TakeSvgLength(std::string_view& text);

// Reads a text that is one length, with space around it at most.
std::optional<SvgLength> ParseSvgLength(std::string_view text);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_VALUES_HPP_
