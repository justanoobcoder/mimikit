#include "image/svg_values.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <system_error>

namespace mimikit {
namespace {

struct NamedColor {
  std::string_view name{};
  uint32_t rgb = 0;
};

// The named colors of CSS, sorted by name.
constexpr std::array<NamedColor, 148> kNamedColors{{
  {"aliceblue", 0xf0f8ff},
  {"antiquewhite", 0xfaebd7},
  {"aqua", 0x00ffff},
  {"aquamarine", 0x7fffd4},
  {"azure", 0xf0ffff},
  {"beige", 0xf5f5dc},
  {"bisque", 0xffe4c4},
  {"black", 0x000000},
  {"blanchedalmond", 0xffebcd},
  {"blue", 0x0000ff},
  {"blueviolet", 0x8a2be2},
  {"brown", 0xa52a2a},
  {"burlywood", 0xdeb887},
  {"cadetblue", 0x5f9ea0},
  {"chartreuse", 0x7fff00},
  {"chocolate", 0xd2691e},
  {"coral", 0xff7f50},
  {"cornflowerblue", 0x6495ed},
  {"cornsilk", 0xfff8dc},
  {"crimson", 0xdc143c},
  {"cyan", 0x00ffff},
  {"darkblue", 0x00008b},
  {"darkcyan", 0x008b8b},
  {"darkgoldenrod", 0xb8860b},
  {"darkgray", 0xa9a9a9},
  {"darkgreen", 0x006400},
  {"darkgrey", 0xa9a9a9},
  {"darkkhaki", 0xbdb76b},
  {"darkmagenta", 0x8b008b},
  {"darkolivegreen", 0x556b2f},
  {"darkorange", 0xff8c00},
  {"darkorchid", 0x9932cc},
  {"darkred", 0x8b0000},
  {"darksalmon", 0xe9967a},
  {"darkseagreen", 0x8fbc8f},
  {"darkslateblue", 0x483d8b},
  {"darkslategray", 0x2f4f4f},
  {"darkslategrey", 0x2f4f4f},
  {"darkturquoise", 0x00ced1},
  {"darkviolet", 0x9400d3},
  {"deeppink", 0xff1493},
  {"deepskyblue", 0x00bfff},
  {"dimgray", 0x696969},
  {"dimgrey", 0x696969},
  {"dodgerblue", 0x1e90ff},
  {"firebrick", 0xb22222},
  {"floralwhite", 0xfffaf0},
  {"forestgreen", 0x228b22},
  {"fuchsia", 0xff00ff},
  {"gainsboro", 0xdcdcdc},
  {"ghostwhite", 0xf8f8ff},
  {"gold", 0xffd700},
  {"goldenrod", 0xdaa520},
  {"gray", 0x808080},
  {"green", 0x008000},
  {"greenyellow", 0xadff2f},
  {"grey", 0x808080},
  {"honeydew", 0xf0fff0},
  {"hotpink", 0xff69b4},
  {"indianred", 0xcd5c5c},
  {"indigo", 0x4b0082},
  {"ivory", 0xfffff0},
  {"khaki", 0xf0e68c},
  {"lavender", 0xe6e6fa},
  {"lavenderblush", 0xfff0f5},
  {"lawngreen", 0x7cfc00},
  {"lemonchiffon", 0xfffacd},
  {"lightblue", 0xadd8e6},
  {"lightcoral", 0xf08080},
  {"lightcyan", 0xe0ffff},
  {"lightgoldenrodyellow", 0xfafad2},
  {"lightgray", 0xd3d3d3},
  {"lightgreen", 0x90ee90},
  {"lightgrey", 0xd3d3d3},
  {"lightpink", 0xffb6c1},
  {"lightsalmon", 0xffa07a},
  {"lightseagreen", 0x20b2aa},
  {"lightskyblue", 0x87cefa},
  {"lightslategray", 0x778899},
  {"lightslategrey", 0x778899},
  {"lightsteelblue", 0xb0c4de},
  {"lightyellow", 0xffffe0},
  {"lime", 0x00ff00},
  {"limegreen", 0x32cd32},
  {"linen", 0xfaf0e6},
  {"magenta", 0xff00ff},
  {"maroon", 0x800000},
  {"mediumaquamarine", 0x66cdaa},
  {"mediumblue", 0x0000cd},
  {"mediumorchid", 0xba55d3},
  {"mediumpurple", 0x9370db},
  {"mediumseagreen", 0x3cb371},
  {"mediumslateblue", 0x7b68ee},
  {"mediumspringgreen", 0x00fa9a},
  {"mediumturquoise", 0x48d1cc},
  {"mediumvioletred", 0xc71585},
  {"midnightblue", 0x191970},
  {"mintcream", 0xf5fffa},
  {"mistyrose", 0xffe4e1},
  {"moccasin", 0xffe4b5},
  {"navajowhite", 0xffdead},
  {"navy", 0x000080},
  {"oldlace", 0xfdf5e6},
  {"olive", 0x808000},
  {"olivedrab", 0x6b8e23},
  {"orange", 0xffa500},
  {"orangered", 0xff4500},
  {"orchid", 0xda70d6},
  {"palegoldenrod", 0xeee8aa},
  {"palegreen", 0x98fb98},
  {"paleturquoise", 0xafeeee},
  {"palevioletred", 0xdb7093},
  {"papayawhip", 0xffefd5},
  {"peachpuff", 0xffdab9},
  {"peru", 0xcd853f},
  {"pink", 0xffc0cb},
  {"plum", 0xdda0dd},
  {"powderblue", 0xb0e0e6},
  {"purple", 0x800080},
  {"rebeccapurple", 0x663399},
  {"red", 0xff0000},
  {"rosybrown", 0xbc8f8f},
  {"royalblue", 0x4169e1},
  {"saddlebrown", 0x8b4513},
  {"salmon", 0xfa8072},
  {"sandybrown", 0xf4a460},
  {"seagreen", 0x2e8b57},
  {"seashell", 0xfff5ee},
  {"sienna", 0xa0522d},
  {"silver", 0xc0c0c0},
  {"skyblue", 0x87ceeb},
  {"slateblue", 0x6a5acd},
  {"slategray", 0x708090},
  {"slategrey", 0x708090},
  {"snow", 0xfffafa},
  {"springgreen", 0x00ff7f},
  {"steelblue", 0x4682b4},
  {"tan", 0xd2b48c},
  {"teal", 0x008080},
  {"thistle", 0xd8bfd8},
  {"tomato", 0xff6347},
  {"turquoise", 0x40e0d0},
  {"violet", 0xee82ee},
  {"wheat", 0xf5deb3},
  {"white", 0xffffff},
  {"whitesmoke", 0xf5f5f5},
  {"yellow", 0xffff00},
  {"yellowgreen", 0x9acd32},
}};
static_assert(std::ranges::is_sorted(kNamedColors, {}, &NamedColor::name));

struct Unit {
  std::string_view name{};
  double pixels = 1;
};

// At 96 dpi. There is no text, so em and ex are those of the usual 16 px font.
constexpr std::array<Unit, 9> kUnits{{
  {"px", 1},
  {"pt", 96.0 / 72},
  {"pc", 16},
  {"mm", 96 / 25.4},
  {"cm", 96 / 2.54},
  {"in", 96},
  {"em", 16},
  {"rem", 16},
  {"ex", 8},
}};

// Returns whether a number that does not fit into a double is too close to 0 for that, rather than
// too large. from_chars does not tell.
bool IsTooSmall(std::string_view number) {
  const size_t e = std::min(number.find_first_of("eE"), number.size());
  const std::string_view mantissa = number.substr(0, e);
  std::string_view digits = number.substr(std::min(e + 1, number.size()));
  const bool negative = digits.starts_with('-');
  if (negative || digits.starts_with('+')) {
    digits.remove_prefix(1);
  }
  // Far more than any mantissa that is in memory can make up for.
  constexpr int64_t kHuge = int64_t{1} << 50;
  int64_t exponent = 0;
  if (std::from_chars(digits.data(), digits.data() + digits.size(), exponent).ec ==
      std::errc::result_out_of_range) {
    exponent = kHuge;
  }
  exponent = std::min(exponent, kHuge);
  // The power of ten of the first digit that is not 0.
  const auto point = static_cast<int64_t>(std::min(mantissa.find('.'), mantissa.size()));
  const auto first = static_cast<int64_t>(mantissa.find_first_not_of("0."));
  const int64_t power = first < point ? point - first - 1 : point - first;
  return power + (negative ? -exponent : exponent) < 0;
}

char ToLower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

SvgColor FromRgb(uint32_t rgb) {
  return {.r = static_cast<uint8_t>(rgb >> 16),
          .g = static_cast<uint8_t>(rgb >> 8),
          .b = static_cast<uint8_t>(rgb)};
}

// Reads the digits after a '#'.
std::optional<SvgColor> ParseHexColor(std::string_view digits) {
  uint32_t value = 0;
  const auto [end, error] =
    std::from_chars(digits.data(), digits.data() + digits.size(), value, 16);
  if (error != std::errc{} || end != digits.data() + digits.size()) {
    return std::nullopt;
  }
  const size_t size = digits.size();
  if (size == 3 || size == 4) {
    // Each digit stands for two of the same.
    uint32_t wide = 0;
    for (size_t i = size; i > 0; --i) {
      wide = (wide << 8) | (((value >> (4 * (i - 1))) & 0xF) * 0x11);
    }
    value = wide;
  } else if (size != 6 && size != 8) {
    return std::nullopt;
  }
  if (size == 3 || size == 6) {
    return FromRgb(value);
  }
  SvgColor color = FromRgb(value >> 8);
  color.a = (value & 0xFF) / 255.0;
  return color;
}

// A number in a function of a color.
struct Component {
  double value = 0;
  bool percent = false;
};

std::optional<Component> TakeComponent(std::string_view& text) {
  const std::optional<double> number = TakeSvgNumber(text);
  if (!number) {
    return std::nullopt;
  }
  const bool percent = text.starts_with('%');
  text.remove_prefix(percent ? 1 : 0);
  return Component{.value = *number, .percent = percent};
}

// Returns the degrees of a hue.
std::optional<double> TakeHue(std::string_view& text) {
  const std::optional<double> number = TakeSvgNumber(text);
  if (!number) {
    return std::nullopt;
  }
  constexpr std::array<Unit, 4> kAngles{
    {{"deg", 1}, {"grad", 0.9}, {"rad", 57.29577951308232}, {"turn", 360}}};
  for (const Unit& angle : kAngles) {
    if (EqualsSvgIgnoringCase(text.substr(0, angle.name.size()), angle.name)) {
      text.remove_prefix(angle.name.size());
      const double degrees = *number * angle.pixels;
      return std::isfinite(degrees) ? std::optional(degrees) : std::nullopt;
    }
  }
  return number;
}

uint8_t ToByte(double value) {
  return static_cast<uint8_t>(std::lround(std::clamp(value, 0.0, 255.0)));
}

SvgColor FromHsl(double hue, double saturation, double lightness) {
  hue = std::fmod(hue, 360);
  hue += hue < 0 ? 360 : 0;
  saturation = std::clamp(saturation, 0.0, 1.0);
  lightness = std::clamp(lightness, 0.0, 1.0);
  const double chroma = saturation * std::min(lightness, 1 - lightness);
  const auto channel = [&](double n) {
    const double k = std::fmod(n + (hue / 30), 12);
    return ToByte(255 * (lightness - (chroma * std::clamp(std::min(k - 3, 9 - k), -1.0, 1.0))));
  };
  return {.r = channel(0), .g = channel(8), .b = channel(4)};
}

// Reads what follows the '(' of rgb() or hsl().
std::optional<SvgColor> ParseColorFunction(std::string_view text, bool hsl) {
  SkipSvgSpace(text);
  double hue = 0;
  if (hsl) {
    const std::optional<double> degrees = TakeHue(text);
    if (!degrees) {
      return std::nullopt;
    }
    hue = *degrees;
    SkipSvgSeparator(text);
  }
  std::array<Component, 3> parts{};
  for (size_t i = hsl ? 1 : 0; i < parts.size(); ++i) {
    const std::optional<Component> part = TakeComponent(text);
    if (!part) {
      return std::nullopt;
    }
    parts[i] = *part;
    SkipSvgSpace(text);
    if (i + 1 < parts.size()) {
      SkipSvgSeparator(text);
    }
  }
  double alpha = 1;
  if (text.starts_with(',') || text.starts_with('/')) {
    text.remove_prefix(1);
    SkipSvgSpace(text);
    const std::optional<Component> part = TakeComponent(text);
    if (!part) {
      return std::nullopt;
    }
    alpha = std::clamp(part->percent ? part->value / 100 : part->value, 0.0, 1.0);
    SkipSvgSpace(text);
  }
  if (text != ")") {
    return std::nullopt;
  }
  SvgColor color;
  if (hsl) {
    color = FromHsl(hue, parts[1].value / 100, parts[2].value / 100);
  } else {
    const auto byte = [](const Component& part) {
      return ToByte(part.percent ? part.value * 255 / 100 : part.value);
    };
    color = {.r = byte(parts[0]), .g = byte(parts[1]), .b = byte(parts[2])};
  }
  color.a = alpha;
  return color;
}

std::optional<SvgColor> FindNamedColor(std::string_view name) {
  std::array<char, 20> lower{};  // As long as the longest name.
  if (name.size() > lower.size()) {
    return std::nullopt;
  }
  std::ranges::transform(name, lower.begin(), ToLower);
  const std::string_view key(lower.data(), name.size());
  if (key == "transparent") {
    return SvgColor{.a = 0};
  }
  const auto* found = std::ranges::lower_bound(kNamedColors, key, {}, &NamedColor::name);
  if (found == kNamedColors.end() || found->name != key) {
    return std::nullopt;
  }
  return FromRgb(found->rgb);
}

}  // namespace

void SkipSvgSpace(std::string_view& text) {
  text.remove_prefix(std::min(text.find_first_not_of(kSvgSpace), text.size()));
}

std::string_view TrimSvgSpace(std::string_view text) {
  SkipSvgSpace(text);
  // npos + 1 is 0.
  return text.substr(0, text.find_last_not_of(kSvgSpace) + 1);
}

bool EqualsSvgIgnoringCase(std::string_view text, std::string_view lower_case) {
  return std::ranges::equal(text, lower_case, {}, ToLower);
}

std::string_view TakeSvgListItem(std::string_view& text) {
  const size_t end = std::min(text.find(','), text.size());
  const std::string_view item = TrimSvgSpace(text.substr(0, end));
  text.remove_prefix(std::min(end + 1, text.size()));
  return item;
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
  const auto size = static_cast<size_t>(end - digits.data());
  if (error == std::errc::invalid_argument ||
      (error == std::errc::result_out_of_range && !IsTooSmall(digits.substr(0, size)))) {
    return std::nullopt;
  }
  // `number` is still 0 if it was too small.
  text = digits.substr(size);
  return negative ? -number : number;
}

std::optional<SvgColor> ParseSvgColor(std::string_view text) {
  text = TrimSvgSpace(text);
  if (text.starts_with('#')) {
    return ParseHexColor(text.substr(1));
  }
  const size_t open = text.find('(');
  if (open == std::string_view::npos) {
    return FindNamedColor(text);
  }
  const std::string_view name = text.substr(0, open);
  const bool rgb = EqualsSvgIgnoringCase(name, "rgb") || EqualsSvgIgnoringCase(name, "rgba");
  const bool hsl = EqualsSvgIgnoringCase(name, "hsl") || EqualsSvgIgnoringCase(name, "hsla");
  if (!rgb && !hsl) {
    return std::nullopt;
  }
  return ParseColorFunction(text.substr(open + 1), hsl);
}

std::optional<SvgLength> TakeSvgLength(std::string_view& text) {
  std::string_view rest = text;
  const std::optional<double> number = TakeSvgNumber(rest);
  if (!number) {
    return std::nullopt;
  }
  SvgLength length{.value = *number};
  if (rest.starts_with('%')) {
    length.percent = true;
    rest.remove_prefix(1);
  } else {
    size_t size = 0;
    while (size < rest.size() && ToLower(rest[size]) >= 'a' && ToLower(rest[size]) <= 'z') {
      ++size;
    }
    if (size > 0) {
      const std::string_view name = rest.substr(0, size);
      const auto* unit = std::ranges::find_if(
        kUnits, [name](const Unit& known) { return EqualsSvgIgnoringCase(name, known.name); });
      if (unit == kUnits.end() || !std::isfinite(*number * unit->pixels)) {
        return std::nullopt;
      }
      length.value *= unit->pixels;
      rest.remove_prefix(size);
    }
  }
  text = rest;
  return length;
}

std::optional<SvgLength> ParseSvgLength(std::string_view text) {
  text = TrimSvgSpace(text);
  const std::optional<SvgLength> length = TakeSvgLength(text);
  return text.empty() ? length : std::nullopt;
}

}  // namespace mimikit
