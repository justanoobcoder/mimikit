#include "image/svg_renderer_internal.hpp"

namespace mimikit::svg {
namespace {

// Reads the angle of an `orient`, in radians. One with a mistake is 0.
double ParseAngle(std::string_view text) {
  constexpr double kDegree = std::numbers::pi / 180;
  const std::optional<double> number = TakeSvgNumber(text);
  if (!number) {
    return 0;
  }
  if (text.empty() || EqualsSvgIgnoringCase(text, "deg")) {
    return std::fmod(*number, 360.0) * kDegree;
  }
  if (EqualsSvgIgnoringCase(text, "grad")) {
    return std::fmod(*number, 400.0) * 0.9 * kDegree;
  }
  if (EqualsSvgIgnoringCase(text, "rad")) {
    return *number;
  }
  return EqualsSvgIgnoringCase(text, "turn") ? std::fmod(*number, 1.0) * 2 * std::numbers::pi : 0;
}

}  // namespace

bool HasMarkers(SvgKind kind, const SvgStyle& style) {
  const bool takes = kind == SvgKind::kLine || kind == SvgKind::kPath ||
                     kind == SvgKind::kPolygon || kind == SvgKind::kPolyline;
  return takes && (style.marker_start || style.marker_mid || style.marker_end);
}

std::optional<Renderer::Marker> Renderer::ResolveMarker(std::optional<std::string_view> id,
                                                        const SvgStyle& shape,
                                                        const Viewport& viewport) {
  const std::optional<size_t> index = Reference(id, SvgKind::kMarker);
  // A marker on a line within itself is not drawn again.
  if (!index || Active(*index) || !Read(*index)) {
    return std::nullopt;
  }
  const SvgElement& element = document_.elements()[*index];
  const auto side = [&](std::string_view name, Axis axis) {
    return viewport.Resolve(Length(*index, name).value_or(SvgLength{.value = 3}), axis);
  };
  const std::optional<Nested> nested =
    FitViewBox(*index, 0, 0, side("markerWidth", Axis::kX), side("markerHeight", Axis::kY));
  if (!nested) {
    return std::nullopt;
  }
  const double scale = element.Attribute("markerUnits") == "userSpaceOnUse"
                         ? 1
                         : viewport.Resolve(shape.stroke_width, Axis::kOther);
  const SvgPoint reference =
    nested->matrix.Map({Coordinate(*index, "refX", nested->viewport, Axis::kX),
                        Coordinate(*index, "refY", nested->viewport, Axis::kY)});
  Marker marker{
    .index = *index,
    .style = StyleInPlace(*index),
    .nested = *nested,
    .matrix = {.a = scale, .d = scale, .e = -reference.x * scale, .f = -reference.y * scale}};
  const std::string_view orient = TrimSvgSpace(element.Attribute("orient"));
  marker.reverse_start = orient == "auto-start-reverse";
  if (orient != "auto" && !marker.reverse_start) {
    marker.angle = ParseAngle(orient);
  }
  return marker;
}

std::vector<SvgVertex> Renderer::MarkedVertices(size_t index, const SvgStyle& style,
                                                const Viewport& viewport) {
  if (!Read(index)) {
    return {};
  }
  const SvgPath path = ShapePath(index, viewport);
  if (!path.Bounds() || !Charge(path.verbs().size() * kPointWork)) {
    return {};
  }
  std::vector<SvgVertex> vertices = SvgPathVertices(path);
  if (!style.marker_mid) {
    // A copy, to not hold the memory of the others.
    return {vertices.front(), vertices.back()};
  }
  return vertices;
}

template <typename Use>
void Renderer::ForEachMarker(size_t index, const SvgStyle& style, const Viewport& viewport,
                             Use use) {
  const std::vector<SvgVertex> vertices = MarkedVertices(index, style, viewport);
  const uint64_t bytes = vertices.capacity() * sizeof(SvgVertex);
  if (vertices.empty() || !Take(bytes)) {
    return;
  }
  const std::span<const SvgVertex> all = vertices;
  const auto each = [&](std::optional<std::string_view> id, std::span<const SvgVertex> at,
                        bool start) {
    const std::optional<Marker> marker = ResolveMarker(id, style, viewport);
    if (!marker) {
      return;
    }
    active_.push_back(marker->index);
    for (const SvgVertex& vertex : at) {
      if (!Charge(kElementWork)) {
        break;
      }
      const double turned =
        vertex.Angle() + (start && marker->reverse_start ? std::numbers::pi : 0);
      const double angle = marker->angle.value_or(turned);
      const double cos = std::cos(angle);
      const double sin = std::sin(angle);
      const SvgMatrix place{
        .a = cos, .b = sin, .c = -sin, .d = cos, .e = vertex.point.x, .f = vertex.point.y};
      use(*marker, place.Times(marker->matrix));
    }
    active_.pop_back();
  };
  each(style.marker_start, all.first(1), true);
  each(style.marker_mid, all.subspan(1, all.size() - 2), false);
  each(style.marker_end, all.last(1), false);
  Give(bytes);
}

void Renderer::MeasureMarkers(size_t index, const SvgStyle& style, const Viewport& viewport,
                              Bounds& bounds) {
  size_t measured = SvgElement::kNone;
  std::optional<SvgRect> own;
  ForEachMarker(index, style, viewport, [&](const Marker& marker, const SvgMatrix& matrix) {
    if (measured != marker.index) {
      measured = marker.index;
      own = marker.nested.rect;
      if (marker.style.overflow_visible) {
        own.reset();
        Unite(own, MeasureChildren(marker.index, marker.style, marker.nested.viewport).paint,
              marker.nested.matrix);
      }
    }
    Unite(bounds.paint, own, matrix);
  });
}

void Renderer::DrawMarkers(size_t index, const SvgStyle& style, const Frame& frame,
                           SvgSurface& target) {
  const Level level(*this);
  if (error_ != nullptr) {
    return;
  }
  ForEachMarker(index, style, frame.viewport, [&](const Marker& marker, const SvgMatrix& matrix) {
    const Frame own{.matrix = frame.matrix.Times(matrix), .viewport = frame.viewport};
    if (Visit(marker.index) && IsDrawable(own.matrix)) {
      DrawNested(marker.index, marker.style, own, target, marker.nested);
    }
  });
}

}  // namespace mimikit::svg
