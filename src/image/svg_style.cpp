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

// Returns false if `text` is none of the keywords.
template <typename Value, size_t Size>
bool SetKeyword(std::string_view text, const std::array<Keyword<Value>, Size>& keywords,
                Value& value) {
  for (const Keyword<Value>& keyword : keywords) {
    if (Is(text, keyword.name)) {
      value = keyword.value;
      return true;
    }
  }
  return false;
}

constexpr std::array<Keyword<SvgFillRule>, 2> kFillRules{
  {{"nonzero", SvgFillRule::kNonZero}, {"evenodd", SvgFillRule::kEvenOdd}}};
constexpr std::array<Keyword<SvgCap>, 3> kCaps{
  {{"butt", SvgCap::kButt}, {"round", SvgCap::kRound}, {"square", SvgCap::kSquare}}};
constexpr std::array<Keyword<SvgJoin>, 3> kJoins{
  {{"miter", SvgJoin::kMiter}, {"round", SvgJoin::kRound}, {"bevel", SvgJoin::kBevel}}};
constexpr std::array<Keyword<bool>, 3> kVisibilities{
  {{"visible", true}, {"hidden", false}, {"collapse", false}}};
constexpr std::array<Keyword<bool>, 5> kOverflows{
  {{"visible", true}, {"auto", true}, {"hidden", false}, {"scroll", false}, {"clip", false}}};
// All but "none" are the same for an SVG.
constexpr std::array<Keyword<bool>, 24> kDisplays{{{"none", false},
                                                   {"inline", true},
                                                   {"block", true},
                                                   {"inline-block", true},
                                                   {"contents", true},
                                                   {"flex", true},
                                                   {"inline-flex", true},
                                                   {"grid", true},
                                                   {"inline-grid", true},
                                                   {"flow-root", true},
                                                   {"list-item", true},
                                                   {"run-in", true},
                                                   {"compact", true},
                                                   {"marker", true},
                                                   {"table", true},
                                                   {"inline-table", true},
                                                   {"table-row-group", true},
                                                   {"table-header-group", true},
                                                   {"table-footer-group", true},
                                                   {"table-row", true},
                                                   {"table-column-group", true},
                                                   {"table-column", true},
                                                   {"table-cell", true},
                                                   {"table-caption", true}}};
constexpr std::array<Keyword<SvgPaintStep>, 3> kPaintSteps{{{"fill", SvgPaintStep::kFill},
                                                            {"stroke", SvgPaintStep::kStroke},
                                                            {"markers", SvgPaintStep::kMarkers}}};
constexpr std::array<Keyword<bool>, 2> kMaskTypes{{{"luminance", false}, {"alpha", true}}};

void CopyProperty(const SvgStyle& from, SvgProperty property, SvgStyle& to) {
  switch (property) {
    case SvgProperty::kClipPath:
      to.clip_path = from.clip_path;
      break;
    case SvgProperty::kClipRule:
      to.clip_rule = from.clip_rule;
      break;
    case SvgProperty::kColor:
      to.color = from.color;
      break;
    case SvgProperty::kDisplay:
      to.shown = from.shown;
      break;
    case SvgProperty::kFill:
      to.fill = from.fill;
      break;
    case SvgProperty::kFillOpacity:
      to.fill_opacity = from.fill_opacity;
      break;
    case SvgProperty::kFillRule:
      to.fill_rule = from.fill_rule;
      break;
    case SvgProperty::kMarkerEnd:
      to.marker_end = from.marker_end;
      break;
    case SvgProperty::kMarkerMid:
      to.marker_mid = from.marker_mid;
      break;
    case SvgProperty::kMarkerStart:
      to.marker_start = from.marker_start;
      break;
    case SvgProperty::kMask:
      to.mask = from.mask;
      break;
    case SvgProperty::kMaskType:
      to.mask_alpha = from.mask_alpha;
      break;
    case SvgProperty::kOpacity:
      to.opacity = from.opacity;
      break;
    case SvgProperty::kOverflow:
      to.overflow_visible = from.overflow_visible;
      break;
    case SvgProperty::kPaintOrder:
      to.paint_order = from.paint_order;
      break;
    case SvgProperty::kStopColor:
      to.stop_color = from.stop_color;
      break;
    case SvgProperty::kStopOpacity:
      to.stop_opacity = from.stop_opacity;
      break;
    case SvgProperty::kStroke:
      to.stroke = from.stroke;
      break;
    case SvgProperty::kStrokeDasharray:
      to.dasharray = from.dasharray;
      break;
    case SvgProperty::kStrokeDashoffset:
      to.dash_offset = from.dash_offset;
      break;
    case SvgProperty::kStrokeLinecap:
      to.cap = from.cap;
      break;
    case SvgProperty::kStrokeLinejoin:
      to.join = from.join;
      break;
    case SvgProperty::kStrokeMiterlimit:
      to.miter_limit = from.miter_limit;
      break;
    case SvgProperty::kStrokeOpacity:
      to.stroke_opacity = from.stroke_opacity;
      break;
    case SvgProperty::kStrokeWidth:
      to.stroke_width = from.stroke_width;
      break;
    case SvgProperty::kVisibility:
      to.visible = from.visible;
      break;
  }
}

bool SetOpacity(std::string_view value, double& opacity) {
  const std::optional<double> number = ParseSvgFraction(value);
  if (number) {
    opacity = std::clamp(*number, 0.0, 1.0);
  }
  return number.has_value();
}

bool SetPaint(std::string_view value, SvgPaint& paint) {
  const std::optional<SvgPaint> parsed = ParsePaint(value);
  if (parsed) {
    paint = *parsed;
  }
  return parsed.has_value();
}

// Sets the id of a reference from "url(#id)" or "none".
bool SetReference(std::string_view value, std::optional<std::string_view>& id) {
  if (Is(value, "none")) {
    id.reset();
    return true;
  }
  const std::optional<std::string_view> url = TakeUrl(value);
  if (url) {
    id = url;
  }
  return url.has_value();
}

// Reads "normal", or the parts in their order, where those left out come last as usual.
template <size_t Size>
bool SetPaintOrder(std::string_view value, std::array<SvgPaintStep, Size>& order) {
  std::array<SvgPaintStep, Size> steps{};
  size_t count = 0;
  const auto add = [&](SvgPaintStep step) {
    const bool there = std::ranges::contains(std::span(steps).first(count), step);
    if (!there) {
      steps[count++] = step;
    }
    return !there;
  };
  while (!value.empty() && !Is(value, "normal")) {
    const size_t end = std::min(value.find_first_of(kSvgSpace), value.size());
    SvgPaintStep step{};
    if (!SetKeyword(value.substr(0, end), kPaintSteps, step) || !add(step)) {
      return false;
    }
    value.remove_prefix(end);
    SkipSvgSpace(value);
    if (Is(value, "normal")) {
      return false;
    }
  }
  for (const Keyword<SvgPaintStep>& step : kPaintSteps) {
    add(step.value);
  }
  order = steps;
  return true;
}

// Returns false, with nothing set, for a value that is not valid.
bool SetProperty(SvgProperty property, std::string_view value, SvgStyle& style) {
  switch (property) {
    case SvgProperty::kClipPath:
      return SetReference(value, style.clip_path);
    case SvgProperty::kClipRule:
      return SetKeyword(value, kFillRules, style.clip_rule);
    case SvgProperty::kColor: {
      // The color of the parent, which is there already.
      if (Is(value, "currentcolor")) {
        return true;
      }
      const std::optional<SvgColor> color = ParseSvgColor(value);
      style.color = color.value_or(style.color);
      return color.has_value();
    }
    case SvgProperty::kDisplay:
      return SetKeyword(value, kDisplays, style.shown);
    case SvgProperty::kFill:
      return SetPaint(value, style.fill);
    case SvgProperty::kFillOpacity:
      return SetOpacity(value, style.fill_opacity);
    case SvgProperty::kFillRule:
      return SetKeyword(value, kFillRules, style.fill_rule);
    case SvgProperty::kMarkerEnd:
      return SetReference(value, style.marker_end);
    case SvgProperty::kMarkerMid:
      return SetReference(value, style.marker_mid);
    case SvgProperty::kMarkerStart:
      return SetReference(value, style.marker_start);
    case SvgProperty::kMask:
      return SetReference(value, style.mask);
    case SvgProperty::kMaskType:
      return SetKeyword(value, kMaskTypes, style.mask_alpha);
    case SvgProperty::kOpacity:
      return SetOpacity(value, style.opacity);
    case SvgProperty::kOverflow:
      return SetKeyword(value, kOverflows, style.overflow_visible);
    case SvgProperty::kPaintOrder:
      return SetPaintOrder(value, style.paint_order);
    case SvgProperty::kStopColor:
      return SetPaint(value, style.stop_color);
    case SvgProperty::kStopOpacity:
      return SetOpacity(value, style.stop_opacity);
    case SvgProperty::kStroke:
      return SetPaint(value, style.stroke);
    case SvgProperty::kStrokeDasharray: {
      const bool none = Is(value, "none");
      if (!none && !ParseSvgDasharray(value)) {
        return false;
      }
      style.dasharray = none ? std::string_view{} : value;
      return true;
    }
    case SvgProperty::kStrokeDashoffset: {
      const std::optional<SvgLength> length = ParseSvgLength(value);
      style.dash_offset = length.value_or(style.dash_offset);
      return length.has_value();
    }
    case SvgProperty::kStrokeLinecap:
      return SetKeyword(value, kCaps, style.cap);
    case SvgProperty::kStrokeLinejoin:
      return SetKeyword(value, kJoins, style.join);
    case SvgProperty::kStrokeMiterlimit: {
      const std::optional<double> limit = ParseSvgFraction(value);
      if (!limit || *limit < 1) {
        return false;
      }
      style.miter_limit = *limit;
      return true;
    }
    case SvgProperty::kStrokeOpacity:
      return SetOpacity(value, style.stroke_opacity);
    case SvgProperty::kStrokeWidth: {
      const std::optional<SvgLength> length = ParseSvgLength(value);
      if (!length || length->value < 0) {
        return false;
      }
      style.stroke_width = *length;
      return true;
    }
    case SvgProperty::kVisibility:
      return SetKeyword(value, kVisibilities, style.visible);
  }
  return false;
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

bool IsValidSvgValue(SvgProperty property, std::string_view value) {
  SvgStyle style;
  return Is(value, "inherit") || Is(value, "initial") || Is(value, "unset") ||
         SetProperty(property, value, style);
}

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
      CopyProperty(parent, property, style);
    } else if (Is(value, "initial")) {
      CopyProperty(initial, property, style);
    } else if (!Is(value, "unset")) {  // Which is what is there already.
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
