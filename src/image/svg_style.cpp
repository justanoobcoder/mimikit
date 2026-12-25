#include "image/svg_style.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>

namespace mimikit {
namespace {

bool Is(std::string_view value, std::string_view keyword) {
  return EqualsSvgIgnoringCase(value, keyword);
}

// Takes "url(#id)", with quotes or not. Returns the id, empty for a reference to something else.
std::optional<std::string_view> TakeUrl(std::string_view& text) {
  if (!Is(text.substr(0, 4), "url(")) {
    return std::nullopt;
  }
  const size_t close = text.find(')');
  if (close == std::string_view::npos) {
    return std::nullopt;
  }
  std::string_view target = TrimSvgSpace(text.substr(4, close - 4));
  if (target.size() >= 2 && (target.front() == '"' || target.front() == '\'') &&
      target.back() == target.front()) {
    target = target.substr(1, target.size() - 2);
  }
  text.remove_prefix(close + 1);
  SkipSvgSpace(text);
  return target.starts_with('#') ? target.substr(1) : std::string_view{};
}

std::optional<SvgPaint> ParsePaint(std::string_view text) {
  SvgPaint paint;
  paint.url = TakeUrl(text);
  if (paint.url && text.empty()) {
    return paint;
  }
  if (Is(text, "none")) {
    return paint;
  }
  if (Is(text, "currentcolor")) {
    paint.kind = SvgPaint::Kind::kCurrentColor;
    return paint;
  }
  const std::optional<SvgColor> color = ParseSvgColor(text);
  if (!color) {
    return std::nullopt;
  }
  paint.kind = SvgPaint::Kind::kColor;
  paint.color = *color;
  return paint;
}

template <typename Value>
struct Keyword {
  std::string_view name{};
  Value value{};
};

template <typename Value, size_t Size>
void SetKeyword(std::string_view text, const std::array<Keyword<Value>, Size>& keywords,
                Value& value) {
  for (const Keyword<Value>& keyword : keywords) {
    if (Is(text, keyword.name)) {
      value = keyword.value;
    }
  }
}

constexpr std::array<Keyword<SvgFillRule>, 2> kFillRules{
  {{"nonzero", SvgFillRule::kNonZero}, {"evenodd", SvgFillRule::kEvenOdd}}};
constexpr std::array<Keyword<SvgCap>, 3> kCaps{
  {{"butt", SvgCap::kButt}, {"round", SvgCap::kRound}, {"square", SvgCap::kSquare}}};
constexpr std::array<Keyword<SvgJoin>, 3> kJoins{
  {{"miter", SvgJoin::kMiter}, {"round", SvgJoin::kRound}, {"bevel", SvgJoin::kBevel}}};
constexpr std::array<Keyword<bool>, 3> kVisibilities{
  {{"visible", true}, {"hidden", false}, {"collapse", false}}};
constexpr std::array<Keyword<bool>, 4> kOverflows{
  {{"visible", true}, {"auto", true}, {"hidden", false}, {"scroll", false}}};
constexpr std::array<Keyword<bool>, 2> kMaskTypes{{{"luminance", false}, {"alpha", true}}};

// Copies from `parent` a property that is not inherited by itself.
void InheritProperty(const SvgStyle& parent, SvgProperty property, SvgStyle& style) {
  switch (property) {
    case SvgProperty::kClipPath:
      style.clip_path = parent.clip_path;
      break;
    case SvgProperty::kDisplay:
      style.shown = parent.shown;
      break;
    case SvgProperty::kMask:
      style.mask = parent.mask;
      break;
    case SvgProperty::kMaskType:
      style.mask_alpha = parent.mask_alpha;
      break;
    case SvgProperty::kOpacity:
      style.opacity = parent.opacity;
      break;
    case SvgProperty::kOverflow:
      style.overflow_visible = parent.overflow_visible;
      break;
    case SvgProperty::kStopColor:
      style.stop_color = parent.stop_color;
      break;
    case SvgProperty::kStopOpacity:
      style.stop_opacity = parent.stop_opacity;
      break;
    default:
      break;  // The others have their parent's value already.
  }
}

void SetOpacity(std::string_view value, double& opacity) {
  if (const std::optional<double> number = ParseSvgFraction(value)) {
    opacity = std::clamp(*number, 0.0, 1.0);
  }
}

// Returns the paint that `fill`, `stroke` or `stop-color` sets.
SvgPaint& PaintOf(SvgProperty property, SvgStyle& style) {
  if (property == SvgProperty::kFill) {
    return style.fill;
  }
  return property == SvgProperty::kStroke ? style.stroke : style.stop_color;
}

void SetProperty(SvgProperty property, std::string_view value, SvgStyle& style) {
  switch (property) {
    case SvgProperty::kClipPath:
    case SvgProperty::kMask: {
      auto& target = property == SvgProperty::kMask ? style.mask : style.clip_path;
      std::string_view rest = value;
      if (const std::optional<std::string_view> url = TakeUrl(rest)) {
        target = url;
      } else if (Is(value, "none")) {
        target.reset();
      }
      break;
    }
    case SvgProperty::kClipRule:
      SetKeyword(value, kFillRules, style.clip_rule);
      break;
    case SvgProperty::kColor:
      if (const std::optional<SvgColor> color = ParseSvgColor(value)) {
        style.color = *color;
      }
      break;
    case SvgProperty::kDisplay:
      style.shown = !Is(value, "none");
      break;
    case SvgProperty::kFill:
    case SvgProperty::kStroke:
    case SvgProperty::kStopColor:
      if (const std::optional<SvgPaint> paint = ParsePaint(value)) {
        SvgPaint& target = PaintOf(property, style);
        target = *paint;
      }
      break;
    case SvgProperty::kFillOpacity:
      SetOpacity(value, style.fill_opacity);
      break;
    case SvgProperty::kFillRule:
      SetKeyword(value, kFillRules, style.fill_rule);
      break;
    case SvgProperty::kMaskType:
      SetKeyword(value, kMaskTypes, style.mask_alpha);
      break;
    case SvgProperty::kOpacity:
      SetOpacity(value, style.opacity);
      break;
    case SvgProperty::kOverflow:
      SetKeyword(value, kOverflows, style.overflow_visible);
      break;
    case SvgProperty::kStopOpacity:
      SetOpacity(value, style.stop_opacity);
      break;
    case SvgProperty::kStrokeDasharray:
      if (Is(value, "none")) {
        style.dasharray = {};
      } else if (ParseSvgDasharray(value)) {
        style.dasharray = value;
      }
      break;
    case SvgProperty::kStrokeDashoffset:
      if (const std::optional<SvgLength> length = ParseSvgLength(value)) {
        style.dash_offset = *length;
      }
      break;
    case SvgProperty::kStrokeLinecap:
      SetKeyword(value, kCaps, style.cap);
      break;
    case SvgProperty::kStrokeLinejoin:
      SetKeyword(value, kJoins, style.join);
      break;
    case SvgProperty::kStrokeMiterlimit:
      if (const std::optional<double> limit = ParseSvgFraction(value); limit && *limit >= 1) {
        style.miter_limit = *limit;
      }
      break;
    case SvgProperty::kStrokeOpacity:
      SetOpacity(value, style.stroke_opacity);
      break;
    case SvgProperty::kStrokeWidth:
      if (const std::optional<SvgLength> length = ParseSvgLength(value);
          length && length->value >= 0) {
        style.stroke_width = *length;
      }
      break;
    case SvgProperty::kVisibility:
      SetKeyword(value, kVisibilities, style.visible);
      break;
  }
}

// Returns the matrix of one function of a transform list, or nothing for a mistake.
std::optional<SvgMatrix> TransformMatrix(std::string_view name, std::span<const double> n) {
  const size_t count = n.size();
  const auto radians = [](double degrees) {
    return std::fmod(degrees, 360.0) * std::numbers::pi / 180;
  };
  if (name == "matrix" && count == 6) {
    return SvgMatrix{.a = n[0], .b = n[1], .c = n[2], .d = n[3], .e = n[4], .f = n[5]};
  }
  if (name == "translate" && (count == 1 || count == 2)) {
    return SvgMatrix{.e = n[0], .f = count == 2 ? n[1] : 0};
  }
  if (name == "scale" && (count == 1 || count == 2)) {
    return SvgMatrix{.a = n[0], .d = count == 2 ? n[1] : n[0]};
  }
  if (name == "rotate" && (count == 1 || count == 3)) {
    const double cos = std::cos(radians(n[0]));
    const double sin = std::sin(radians(n[0]));
    const double x = count == 3 ? n[1] : 0;
    const double y = count == 3 ? n[2] : 0;
    return SvgMatrix{.a = cos,
                     .b = sin,
                     .c = -sin,
                     .d = cos,
                     .e = x - (cos * x) + (sin * y),
                     .f = y - (sin * x) - (cos * y)};
  }
  if (name == "skewX" && count == 1) {
    return SvgMatrix{.c = std::tan(radians(n[0]))};
  }
  if (name == "skewY" && count == 1) {
    return SvgMatrix{.b = std::tan(radians(n[0]))};
  }
  return std::nullopt;
}

}  // namespace

SvgStyle ComputeSvgStyle(const SvgStyle& parent, const SvgDeclarations& declared) {
  SvgStyle style = parent;
  const SvgStyle initial;
  style.shown = initial.shown;
  style.mask_alpha = initial.mask_alpha;
  style.opacity = initial.opacity;
  style.overflow_visible = initial.overflow_visible;
  style.stop_opacity = initial.stop_opacity;
  style.stop_color = initial.stop_color;
  style.clip_path = initial.clip_path;
  style.mask = initial.mask;
  for (size_t i = 0; i < kSvgProperties; ++i) {
    const auto property = static_cast<SvgProperty>(i);
    const std::string_view value = declared[property];
    if (value.empty()) {
      continue;
    }
    if (Is(value, "inherit")) {
      InheritProperty(parent, property, style);
    } else {
      SetProperty(property, value, style);
    }
  }
  return style;
}

std::optional<double> ParseSvgFraction(std::string_view text) {
  text = TrimSvgSpace(text);
  std::optional<double> number = TakeSvgNumber(text);
  if (number && text.starts_with('%')) {
    text.remove_prefix(1);
    *number /= 100;
  }
  return text.empty() ? number : std::nullopt;
}

std::optional<std::vector<SvgLength>> ParseSvgDasharray(std::string_view text) {
  std::vector<SvgLength> dashes;
  text = TrimSvgSpace(text);
  while (!text.empty()) {
    const std::optional<SvgLength> length = TakeSvgLength(text);
    if (!length || length->value < 0) {
      return std::nullopt;
    }
    dashes.push_back(*length);
    SkipSvgSeparator(text);
  }
  return dashes;
}

SvgMatrix ParseSvgTransform(std::string_view text) {
  SvgMatrix matrix;
  SkipSvgSpace(text);
  while (!text.empty()) {
    const size_t open = text.find('(');
    if (open == std::string_view::npos) {
      return {};
    }
    const std::string_view name = TrimSvgSpace(text.substr(0, open));
    text.remove_prefix(open + 1);
    SkipSvgSpace(text);
    std::array<double, 6> numbers{};
    size_t count = 0;
    while (!text.starts_with(')')) {
      const std::optional<double> number = TakeSvgNumber(text);
      if (!number || count == numbers.size()) {
        return {};
      }
      numbers[count++] = *number;
      SkipSvgSeparator(text);
    }
    text.remove_prefix(1);
    SkipSvgSeparator(text);
    const std::optional<SvgMatrix> next = TransformMatrix(name, std::span(numbers).first(count));
    if (!next) {
      return {};
    }
    matrix = matrix.Times(*next);
  }
  return matrix;
}

std::optional<SvgRect> ParseSvgViewBox(std::string_view text) {
  std::array<double, 4> numbers{};
  SkipSvgSpace(text);
  for (double& number : numbers) {
    const std::optional<double> next = TakeSvgNumber(text);
    if (!next) {
      return std::nullopt;
    }
    number = *next;
    SkipSvgSeparator(text);
  }
  const auto [x, y, width, height] = numbers;
  if (!text.empty() || width < 0 || height < 0) {
    return std::nullopt;
  }
  return SvgRect{.left = x, .top = y, .right = x + width, .bottom = y + height};
}

SvgMatrix SvgViewBoxMatrix(const SvgRect& view_box, const SvgRect& viewport,
                           std::string_view preserve_aspect_ratio) {
  std::string_view text = TrimSvgSpace(preserve_aspect_ratio);
  if (text.starts_with("defer")) {
    text.remove_prefix(5);
    SkipSvgSpace(text);
  }
  double x = viewport.width() / view_box.width();
  double y = viewport.height() / view_box.height();
  // The part of the space left over that goes before the drawing.
  double before_x = 0.5;
  double before_y = 0.5;
  bool keep = true;
  const std::string_view align =
    text.substr(0, std::min(text.find_first_of(kSvgSpace), text.size()));
  // -1 for a name that is not one.
  const auto part = [](std::string_view name) {
    constexpr std::array<std::string_view, 3> kNames{"Min", "Mid", "Max"};
    const auto* found = std::ranges::find(kNames, name);
    return found == kNames.end() ? -1.0 : static_cast<double>(found - kNames.begin()) / 2;
  };
  if (align == "none") {
    keep = false;
  } else if (align.size() == 8 && align[0] == 'x' && align[4] == 'Y' &&
             part(align.substr(1, 3)) >= 0 && part(align.substr(5, 3)) >= 0) {
    before_x = part(align.substr(1, 3));
    before_y = part(align.substr(5, 3));
  }
  if (keep) {
    const bool slice = text.ends_with("slice");
    x = y = slice ? std::max(x, y) : std::min(x, y);
  }
  return {.a = x,
          .d = y,
          .e = viewport.left - (view_box.left * x) +
               ((viewport.width() - (view_box.width() * x)) * before_x),
          .f = viewport.top - (view_box.top * y) +
               ((viewport.height() - (view_box.height() * y)) * before_y)};
}

}  // namespace mimikit
