#include "image/svg_values.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <system_error>

namespace mimikit {

void SkipSvgSpace(std::string_view& text) {
  text.remove_prefix(std::min(text.find_first_not_of(kSvgSpace), text.size()));
}

void SkipSvgSeparator(std::string_view& text) {
  SkipSvgSpace(text);
  if (text.starts_with(',')) {
    text.remove_prefix(1);
    SkipSvgSpace(text);
  }
}

std::optional<double> TakeSvgNumber(std::string_view& text) {
  std::string_view digits = text;
  const bool negative = digits.starts_with('-');
  if (negative || digits.starts_with('+')) {
    digits.remove_prefix(1);
  }
  // Without this, from_chars would take "inf", "nan" and a second sign.
  if (digits.empty() || digits.find_first_of(".0123456789") != 0) {
    return std::nullopt;
  }
  double number = 0;
  const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), number);
  if (error == std::errc::invalid_argument ||
      (error == std::errc::result_out_of_range && std::abs(number) >= 1)) {
    return std::nullopt;
  }
  text = digits.substr(static_cast<size_t>(end - digits.data()));
  return negative ? -number : number;
}

}  // namespace mimikit
