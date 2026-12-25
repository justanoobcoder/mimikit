#include "image/svg_renderer_internal.hpp"

namespace mimikit::svg {
namespace {

constexpr std::array<std::string_view, 4> kLinearNames{"x1", "y1", "x2", "y2"};
constexpr std::array<std::string_view, 6> kRadialNames{"cx", "cy", "r", "fx", "fy", "fr"};
constexpr std::array<Axis, 4> kLinearAxes{Axis::kX, Axis::kY, Axis::kX, Axis::kY};
constexpr std::array<Axis, 6> kRadialAxes{Axis::kX, Axis::kY, Axis::kOther,
                                          Axis::kX, Axis::kY, Axis::kOther};

// Takes from one gradient of a chain what none before it had.
void ReadGradientAttributes(const SvgElement& element, bool radial, GradientSource& source) {
  const std::string_view units = element.Attribute("gradientUnits");
  if (!source.has_units && (units == "userSpaceOnUse" || units == "objectBoundingBox")) {
    source.has_units = true;
    source.user_space = units == "userSpaceOnUse";
  }
  if (const std::string_view spread = element.Attribute("spreadMethod"); !source.spread) {
    if (spread == "pad") {
      source.spread = SvgSpread::kPad;
    } else if (spread == "reflect") {
      source.spread = SvgSpread::kReflect;
    } else if (spread == "repeat") {
      source.spread = SvgSpread::kRepeat;
    }
  }
  if (const std::string_view transform = element.Attribute("gradientTransform");
      !source.transform && !transform.empty()) {
    source.transform = ParseSvgTransform(transform);
  }
  // A linear and a radial gradient take no coordinates from each other.
  if (radial != (element.kind == SvgKind::kRadialGradient)) {
    return;
  }
  const std::span<const std::string_view> names =
    radial ? std::span<const std::string_view>(kRadialNames) : kLinearNames;
  for (size_t i = 0; i < names.size(); ++i) {
    if (!source.lengths[i]) {
      source.lengths[i] = ParseSvgLength(element.Attribute(names[i]));
    }
  }
}

}  // namespace

std::optional<Fill> Renderer::ResolvePaint(const SvgPaint& paint, const SvgColor& current,
                                           double opacity, const SvgRect& box, const Frame& frame) {
  if (paint.url) {
    std::optional<size_t> server = Reference(paint.url, SvgKind::kLinearGradient);
    if (!server) {
      server = Reference(paint.url, SvgKind::kRadialGradient);
    }
    std::optional<Fill> fill;
    if (server && ResolveGradient(*server, box, frame, fill, opacity)) {
      return fill;
    }
  }
  if (paint.kind == SvgPaint::Kind::kNone) {
    return std::nullopt;
  }
  return Fill{.color = paint.kind == SvgPaint::Kind::kColor ? paint.color : current,
              .opacity = opacity};
}

GradientSource Renderer::ReadGradient(size_t index) {
  const std::span<const SvgElement> elements = document_.elements();
  const bool radial = elements[index].kind == SvgKind::kRadialGradient;
  GradientSource source;
  std::optional<size_t> next = index;
  for (int link = 0; next && link < kMaxGradientLinks && Visit(*next); ++link) {
    const SvgElement& element = elements[*next];
    ReadGradientAttributes(element, radial, source);
    for (size_t child = element.first_child; !source.stops && child != SvgElement::kNone;
         child = elements[child].next_sibling) {
      if (elements[child].kind == SvgKind::kStop) {
        source.stops = next;
      }
    }
    const std::string_view href = TrimSvgSpace(element.Attribute("href"));
    next = href.starts_with('#') ? document_.Find(href.substr(1)) : std::nullopt;
    if (next && elements[*next].kind != SvgKind::kLinearGradient &&
        elements[*next].kind != SvgKind::kRadialGradient) {
      next.reset();
    }
  }
  return source;
}

std::vector<SvgStop> Renderer::ReadStops(size_t gradient) {
  const std::span<const SvgElement> elements = document_.elements();
  const SvgStyle inherited = StyleInPlace(gradient);
  std::vector<SvgStop> stops;
  double last = 0;
  for (size_t child = elements[gradient].first_child; child != SvgElement::kNone && Visit(child);
       child = elements[child].next_sibling) {
    if (elements[child].kind != SvgKind::kStop) {
      continue;
    }
    const SvgStyle style = Style(inherited, child);
    const double offset = ParseSvgFraction(elements[child].Attribute("offset")).value_or(0);
    last = std::max(last, std::clamp(offset, 0.0, 1.0));
    SvgColor color =
      style.stop_color.kind == SvgPaint::Kind::kCurrentColor ? style.color : style.stop_color.color;
    if (style.stop_color.kind == SvgPaint::Kind::kNone) {
      color = {};
    }
    color.a *= style.stop_opacity;
    stops.push_back({.offset = last, .color = color});
  }
  return stops;
}

bool Renderer::ResolveGradient(size_t index, const SvgRect& box, const Frame& frame,
                               std::optional<Fill>& fill, double opacity) {
  const GradientSource source = ReadGradient(index);
  if (!source.stops || error_ != nullptr) {
    return true;  // A gradient without stops paints nothing.
  }
  if (!source.user_space && (!(box.width() > 0) || !(box.height() > 0))) {
    return false;
  }
  const std::vector<SvgStop> stops = ReadStops(*source.stops);
  if (stops.empty() || !Charge(SvgGradient::kColors * 4)) {
    return true;
  }
  const bool radial = document_.elements()[index].kind == SvgKind::kRadialGradient;
  // In the units of the bounding box, percentages are hundredths.
  const Viewport units = source.user_space ? frame.viewport : Viewport{.width = 1, .height = 1};
  const std::span<const Axis> axes =
    radial ? std::span<const Axis>(kRadialAxes) : std::span<const Axis>(kLinearAxes);
  const auto length = [&](size_t i, double otherwise_percent) {
    const SvgLength given =
      source.lengths[i].value_or(SvgLength{.value = otherwise_percent, .percent = true});
    return units.Resolve(given, axes[i]);
  };
  SvgGradient gradient{.radial = radial, .spread = source.spread.value_or(SvgSpread::kPad)};
  bool solid = stops.size() == 1;
  if (radial) {
    gradient.to = {length(0, 50), length(1, 50)};
    gradient.to_radius = length(2, 50);
    if (gradient.to_radius < 0) {
      gradient.to_radius = units.Resolve({.value = 50, .percent = true}, Axis::kOther);
    }
    gradient.from = {source.lengths[3] ? length(3, 0) : gradient.to.x,
                     source.lengths[4] ? length(4, 0) : gradient.to.y};
    gradient.from_radius = std::max(0.0, length(5, 0));
    solid = solid || gradient.to_radius == 0;
  } else {
    gradient.from = {length(0, 0), length(1, 0)};
    gradient.to = {length(2, 100), length(3, 0)};
    solid = solid || gradient.from == gradient.to;
  }
  if (solid) {
    fill = Fill{.color = stops.back().color, .opacity = opacity};
    return true;
  }
  SvgMatrix matrix = frame.matrix;
  if (!source.user_space) {
    matrix = matrix.Times({.a = box.width(), .d = box.height(), .e = box.left, .f = box.top});
  }
  matrix = matrix.Times(source.transform.value_or(SvgMatrix{}));
  if (const std::optional<SvgMatrix> inverse = matrix.Inverse()) {
    gradient.to_gradient = *inverse;
    gradient.SetStops(stops, opacity);
    fill = Fill{.gradient = gradient};
  }
  return true;
}

}  // namespace mimikit::svg
