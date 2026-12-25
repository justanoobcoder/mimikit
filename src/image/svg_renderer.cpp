#include "image/svg_renderer.hpp"

#include <algorithm>
#include <cstring>

#include "image/decoder.hpp"
#include "image/fail.hpp"
#include "image/svg_renderer_internal.hpp"

namespace mimikit {
namespace svg {
namespace {

// Reads the pairs of `points` up to the first mistake.
SvgPath PolylinePath(std::string_view points, bool closed) {
  SvgPath path;
  SkipSvgSpace(points);
  while (true) {
    const std::optional<double> x = TakeSvgNumber(points);
    SkipSvgSeparator(points);
    const std::optional<double> y = x ? TakeSvgNumber(points) : std::nullopt;
    if (!y) {
      break;
    }
    SkipSvgSeparator(points);
    if (path.empty()) {
      path.MoveTo({*x, *y});
    } else {
      path.LineTo({*x, *y});
    }
  }
  if (closed) {
    path.Close();
  }
  return path;
}

// Returns whether a `systemLanguage` names English, which every user counts as reading: a picture
// is the same wherever it is drawn.
bool HasEnglish(std::string_view languages) {
  while (!languages.empty()) {
    const size_t end = std::min(languages.find(','), languages.size());
    const std::string_view language = TrimSvgSpace(languages.substr(0, end));
    if (EqualsSvgIgnoringCase(language.substr(0, language.find('-')), "en")) {
      return true;
    }
    languages.remove_prefix(std::min(end + 1, languages.size()));
  }
  return false;
}

// Maps the points of contours in place.
void MapContours(const SvgMatrix& matrix, std::vector<SvgContour>& contours) {
  for (SvgContour& contour : contours) {
    for (SvgPoint& point : contour.points) {
      point = matrix.Map(point);
    }
  }
}

}  // namespace

void Unite(std::optional<SvgRect>& sum, const std::optional<SvgRect>& rect,
           const SvgMatrix& matrix) {
  if (!rect) {
    return;
  }
  const SvgRect mapped = MapRect(matrix, *rect);
  if (!sum) {
    sum = mapped;
    return;
  }
  sum = SvgRect{.left = std::min(sum->left, mapped.left),
                .top = std::min(sum->top, mapped.top),
                .right = std::max(sum->right, mapped.right),
                .bottom = std::max(sum->bottom, mapped.bottom)};
}

SvgPixelRect PixelsOf(const SvgRect& rect, const SvgPixelRect& clip) {
  const auto bound = [](double value, int low, int high) {
    // NaN takes the low bound.
    return value > low ? static_cast<int>(std::min(value, static_cast<double>(high))) : low;
  };
  return {.left = bound(std::floor(rect.left), clip.left, clip.right),
          .top = bound(std::floor(rect.top), clip.top, clip.bottom),
          .right = bound(std::ceil(rect.right), clip.left, clip.right),
          .bottom = bound(std::ceil(rect.bottom), clip.top, clip.bottom)};
}

bool ConditionsHold(const SvgElement& element) {
  const SvgAttribute* languages = FindSvgAttribute(element.attributes, "systemLanguage");
  return FindSvgAttribute(element.attributes, "requiredExtensions") == nullptr &&
         (languages == nullptr || HasEnglish(languages->value));
}

uint64_t PixelCount(const SvgPixelRect& area) {
  return area.empty() ? 0
                      : static_cast<uint64_t>(area.width()) * static_cast<uint64_t>(area.height());
}

// Returns whether a matrix maps to the pixels with finite numbers and keeps an area.
bool IsDrawable(const SvgMatrix& matrix) { return matrix.Inverse().has_value(); }

bool IsShape(SvgKind kind) {
  switch (kind) {
    case SvgKind::kCircle:
    case SvgKind::kEllipse:
    case SvgKind::kLine:
    case SvgKind::kPath:
    case SvgKind::kPolygon:
    case SvgKind::kPolyline:
    case SvgKind::kRect:
      return true;
    default:
      return false;
  }
}

bool IsContainer(SvgKind kind) {
  return kind == SvgKind::kGroup || kind == SvgKind::kSvg || kind == SvgKind::kSwitch ||
         kind == SvgKind::kUse;
}

// Returns the bounds of the shape of `path` and of its paint.
Bounds ShapeBounds(const SvgPath& path, const SvgStyle& style, const Viewport& viewport) {
  const std::optional<SvgRect> bounds = path.Bounds();
  if (!bounds) {
    return {};
  }
  const SvgRect shape = *bounds;
  SvgRect paint = shape;
  if (style.stroke.url || style.stroke.kind != SvgPaint::Kind::kNone) {
    // How far a stroke reaches past the path, in half widths: a miter or a square cap the most.
    const double reach = std::max(style.join == SvgJoin::kMiter ? style.miter_limit : 1.0,
                                  style.cap == SvgCap::kSquare ? std::numbers::sqrt2 : 1.0);
    const double margin =
      std::max(0.0, viewport.Resolve(style.stroke_width, Axis::kOther)) / 2 * reach;
    paint = {.left = shape.left - margin,
             .top = shape.top - margin,
             .right = shape.right + margin,
             .bottom = shape.bottom + margin};
  }
  return {.shape = shape, .paint = paint};
}

bool Renderer::Visit(size_t index) {
  if (++visits_ > kMaxSvgVisits) {
    SetError("SVG: the drawing has too many elements");
  }
  return Read(index);
}

bool Renderer::Read(size_t index) {
  return Charge(kElementWork + (document_.elements()[index].value_bytes * kByteWork));
}

SvgStyle Renderer::Style(const SvgStyle& parent, size_t index) {
  if (!Charge(document_.CompareCost(index) + (document_.declaration_cost() * kDeclarationWork))) {
    return parent;
  }
  const SvgDeclarations declared = document_.Declared(index);
  // What a style sheet declares is not among the attributes.
  uint64_t bytes = 0;
  for (size_t i = 0; i < kSvgProperties; ++i) {
    bytes += declared[static_cast<SvgProperty>(i)].size();
  }
  Charge(bytes * kByteWork);
  return ComputeSvgStyle(parent, declared);
}

SvgStyle Renderer::StyleInPlace(size_t index) {
  std::vector<size_t> path;
  for (size_t at = index; at != SvgElement::kNone; at = document_.elements()[at].parent) {
    path.push_back(at);
  }
  SvgStyle style;
  for (auto at = path.rbegin(); at != path.rend() && Read(*at); ++at) {
    style = Style(style, *at);
  }
  return style;
}

std::optional<size_t> Renderer::Reference(std::optional<std::string_view> id, SvgKind kind) {
  // An inherited url() is looked up for each element, however long it is.
  if (id && !Charge(id->size() * kByteWork)) {
    return std::nullopt;
  }
  const std::optional<size_t> found = id ? document_.Find(*id) : std::nullopt;
  return found && document_.elements()[*found].kind == kind ? found : std::nullopt;
}

std::optional<size_t> Renderer::UseTarget(size_t use) const {
  const std::string_view href = TrimSvgSpace(document_.elements()[use].Attribute("href"));
  if (!href.starts_with('#') || Active(use)) {
    return std::nullopt;
  }
  const std::optional<size_t> found = document_.Find(href.substr(1));
  if (!found) {
    return std::nullopt;
  }
  const SvgKind kind = document_.elements()[*found].kind;
  if (!IsShape(kind) && !IsContainer(kind) && kind != SvgKind::kSymbol) {
    return std::nullopt;
  }
  // A <use> of what it is in is a mistake.
  for (size_t at = use; at != SvgElement::kNone; at = document_.elements()[at].parent) {
    if (at == *found) {
      return std::nullopt;
    }
  }
  return found;
}

std::optional<size_t> Renderer::SwitchChild(size_t index) {
  const std::span<const SvgElement> elements = document_.elements();
  for (size_t child = elements[index].first_child; child != SvgElement::kNone && Read(child);
       child = elements[child].next_sibling) {
    const SvgKind kind = elements[child].kind;
    if ((IsShape(kind) || IsContainer(kind)) && ConditionsHold(elements[child])) {
      return child;
    }
  }
  return std::nullopt;
}

SvgMatrix Renderer::LocalMatrix(size_t index, const Viewport& viewport) const {
  const SvgElement& element = document_.elements()[index];
  SvgMatrix matrix = ParseSvgTransform(element.Attribute("transform"));
  if (element.kind == SvgKind::kUse) {
    matrix = matrix.Times({.e = Coordinate(index, "x", viewport, Axis::kX),
                           .f = Coordinate(index, "y", viewport, Axis::kY)});
  }
  return matrix;
}

SvgPath Renderer::ShapePath(size_t index, const Viewport& viewport) const {
  const SvgElement& element = document_.elements()[index];
  const auto x = [&](std::string_view name) { return Coordinate(index, name, viewport, Axis::kX); };
  const auto y = [&](std::string_view name) { return Coordinate(index, name, viewport, Axis::kY); };
  // A radius that is not given, or is "auto" or negative, is the other one.
  const auto radii = [&] {
    const auto radius = [&](std::string_view name, Axis axis) -> std::optional<double> {
      const std::optional<SvgLength> length = Length(index, name);
      if (!length || length->value < 0) {
        return std::nullopt;
      }
      return viewport.Resolve(*length, axis);
    };
    const std::optional<double> rx = radius("rx", Axis::kX);
    const std::optional<double> ry = radius("ry", Axis::kY);
    return SvgPoint{rx.value_or(ry.value_or(0)), ry.value_or(rx.value_or(0))};
  };
  switch (element.kind) {
    case SvgKind::kRect: {
      const SvgPoint r = radii();
      return SvgPath::Rect(x("x"), y("y"), x("width"), y("height"), r.x, r.y);
    }
    case SvgKind::kCircle: {
      const double r = Coordinate(index, "r", viewport, Axis::kOther);
      return SvgPath::Ellipse(x("cx"), y("cy"), r, r);
    }
    case SvgKind::kEllipse: {
      const SvgPoint r = radii();
      return SvgPath::Ellipse(x("cx"), y("cy"), r.x, r.y);
    }
    case SvgKind::kLine: {
      SvgPath path;
      path.MoveTo({x("x1"), y("y1")});
      path.LineTo({x("x2"), y("y2")});
      return path;
    }
    case SvgKind::kPolyline:
      return PolylinePath(element.Attribute("points"), false);
    case SvgKind::kPolygon:
      return PolylinePath(element.Attribute("points"), true);
    case SvgKind::kPath:
      return SvgPath::Parse(element.Attribute("d"));
    default:
      return {};
  }
}

SvgStroke Renderer::Stroke(const SvgStyle& style, const Viewport& viewport) {
  SvgStroke stroke{.width = viewport.Resolve(style.stroke_width, Axis::kOther),
                   .cap = style.cap,
                   .join = style.join,
                   .miter_limit = style.miter_limit,
                   .dash_offset = viewport.Resolve(style.dash_offset, Axis::kOther)};
  // An inherited list is parsed for each shape.
  if (!style.dasharray.empty() && Charge(style.dasharray.size() * kByteWork)) {
    if (const auto dashes = ParseSvgDasharray(style.dasharray)) {
      for (const SvgLength& dash : *dashes) {
        stroke.dashes.push_back(viewport.Resolve(dash, Axis::kOther));
      }
    }
  }
  return stroke;
}

void Renderer::ScaleDashes(size_t index, double length, SvgStroke& stroke) const {
  std::string_view text = TrimSvgSpace(document_.elements()[index].Attribute("pathLength"));
  const std::optional<double> said = TakeSvgNumber(text);
  if (!said || !text.empty() || !(*said > 0)) {
    return;
  }
  const double scale = length / *said;
  for (double& dash : stroke.dashes) {
    dash *= scale;
  }
  stroke.dash_offset *= scale;
}

std::optional<Renderer::Nested> Renderer::NestedViewport(size_t index, const Viewport& viewport,
                                                         const UseSize* use_size) const {
  const auto side = [&](std::string_view name, Axis axis, std::optional<SvgLength> given) {
    if (!given) {
      given = Length(index, name);
    }
    const SvgLength length =
      given && given->value >= 0 ? *given : SvgLength{.value = 100, .percent = true};
    return viewport.Resolve(length, axis);
  };
  const double x = Coordinate(index, "x", viewport, Axis::kX);
  const double y = Coordinate(index, "y", viewport, Axis::kY);
  const double width =
    side("width", Axis::kX, use_size != nullptr ? use_size->width : std::nullopt);
  const double height =
    side("height", Axis::kY, use_size != nullptr ? use_size->height : std::nullopt);
  return FitViewBox(index, x, y, width, height);
}

std::optional<Renderer::Nested> Renderer::FitViewBox(size_t index, double x, double y, double width,
                                                     double height) const {
  if (!(width > 0) || !(height > 0)) {
    return std::nullopt;
  }
  Nested nested{.rect = {.left = x, .top = y, .right = x + width, .bottom = y + height},
                .matrix = {.e = x, .f = y},
                .viewport = {.width = width, .height = height}};
  const SvgElement& element = document_.elements()[index];
  if (const auto view_box = ParseSvgViewBox(element.Attribute("viewBox"))) {
    if (!(view_box->width() > 0) || !(view_box->height() > 0)) {
      return std::nullopt;
    }
    nested.matrix =
      SvgViewBoxMatrix(*view_box, nested.rect, element.Attribute("preserveAspectRatio"));
    nested.viewport = {.width = view_box->width(), .height = view_box->height()};
  }
  return nested;
}

void Renderer::MeasureInto(Bounds& sum, size_t index, const SvgStyle& parent,
                           const Viewport& viewport, const UseSize* use_size) {
  if (!Read(index)) {
    return;
  }
  const SvgKind kind = document_.elements()[index].kind;
  if (!IsShape(kind) && !IsContainer(kind) && (kind != SvgKind::kSymbol || use_size == nullptr)) {
    return;
  }
  if (!ConditionsHold(document_.elements()[index])) {
    return;
  }
  const SvgStyle style = Style(parent, index);
  if (!style.shown) {
    return;
  }
  const Bounds bounds = Measure(index, style, viewport, use_size);
  const SvgMatrix matrix = LocalMatrix(index, viewport);
  Unite(sum.shape, bounds.shape, matrix);
  Unite(sum.paint, bounds.paint, matrix);
}

Bounds Renderer::MeasureChildren(size_t index, const SvgStyle& style, const Viewport& viewport) {
  // Outside of a <use>, clip path, mask or marker, an element has one style, and its children the
  // same bounds in the same viewport. Keeping them spares nested groups that each need a layer from
  // measuring all within them again.
  const bool once = active_.empty();
  if (once) {
    const auto found = measured_.find(index);
    if (found != measured_.end() && found->second.viewport == viewport) {
      return found->second.bounds;
    }
  }
  Bounds sum;
  const std::span<const SvgElement> elements = document_.elements();
  if (elements[index].kind == SvgKind::kSwitch) {
    if (const std::optional<size_t> child = SwitchChild(index)) {
      MeasureInto(sum, *child, style, viewport, nullptr);
    }
  } else {
    for (size_t child = elements[index].first_child;
         child != SvgElement::kNone && error_ == nullptr; child = elements[child].next_sibling) {
      MeasureInto(sum, child, style, viewport, nullptr);
    }
  }
  if (once && error_ == nullptr) {
    measured_.insert_or_assign(index, Measured{.viewport = viewport, .bounds = sum});
  }
  return sum;
}

Bounds Renderer::Measure(size_t index, const SvgStyle& style, const Viewport& viewport,
                         const UseSize* use_size) {
  const Level level(*this);
  if (error_ != nullptr) {
    return {};
  }
  const SvgKind kind = document_.elements()[index].kind;
  if (IsShape(kind)) {
    Bounds bounds = ShapeBounds(ShapePath(index, viewport), style, viewport);
    if (HasMarkers(kind, style)) {
      MeasureMarkers(index, style, viewport, bounds);
    }
    return bounds;
  }
  if (kind == SvgKind::kUse) {
    Bounds sum;
    if (const std::optional<size_t> target = UseTarget(index)) {
      const UseSize size{.width = Length(index, "width"), .height = Length(index, "height")};
      active_.push_back(index);
      MeasureInto(sum, *target, style, viewport, &size);
      active_.pop_back();
    }
    return sum;
  }
  if (kind == SvgKind::kGroup || kind == SvgKind::kSwitch) {
    return MeasureChildren(index, style, viewport);
  }
  Bounds sum;
  if (const std::optional<Nested> nested = NestedViewport(index, viewport, use_size)) {
    const Bounds inside = MeasureChildren(index, style, nested->viewport);
    Unite(sum.shape, inside.shape, nested->matrix);
    Unite(sum.paint, inside.paint, nested->matrix);
  }
  return sum;
}

Bounds Renderer::MeasureRoot(const Viewport& viewport) {
  const SvgStyle style = RootStyle();
  return style.shown ? MeasureChildren(0, style, viewport) : Bounds{};
}

void Renderer::DrawRoot(const Frame& frame, SvgSurface& target) {
  if (!Visit(0)) {
    return;
  }
  const SvgStyle style = RootStyle();
  if (!style.shown || style.opacity <= 0) {
    return;
  }
  const std::optional<size_t> clip = Reference(style.clip_path, SvgKind::kClipPath);
  const std::optional<size_t> mask = Reference(style.mask, SvgKind::kMask);
  if (clip || mask || style.opacity < 1) {
    DrawWithEffects(0, style, frame, target, nullptr, clip, mask);
  } else {
    DrawChildren(0, style, frame, target);
  }
}

void Renderer::Draw(size_t index, const SvgStyle& parent, const Frame& frame, SvgSurface& target,
                    const UseSize* use_size) {
  if (!Visit(index)) {
    return;
  }
  const SvgKind kind = document_.elements()[index].kind;
  if (!IsShape(kind) && !IsContainer(kind) && (kind != SvgKind::kSymbol || use_size == nullptr)) {
    return;
  }
  if (!ConditionsHold(document_.elements()[index])) {
    return;
  }
  const Level level(*this);
  if (error_ != nullptr) {
    return;
  }
  const SvgStyle style = Style(parent, index);
  if (!style.shown || style.opacity <= 0) {
    return;
  }
  const Frame own{.matrix = frame.matrix.Times(LocalMatrix(index, frame.viewport)),
                  .viewport = frame.viewport};
  if (!IsDrawable(own.matrix)) {
    return;
  }
  const std::optional<size_t> clip = Reference(style.clip_path, SvgKind::kClipPath);
  const std::optional<size_t> mask = Reference(style.mask, SvgKind::kMask);
  // A shape with one paint is as transparent as that paint, without a layer.
  const bool one_paint = IsShape(kind) && style.stroke.kind == SvgPaint::Kind::kNone &&
                         !style.stroke.url && !HasMarkers(kind, style);
  if (clip || mask || (style.opacity < 1 && !one_paint)) {
    DrawWithEffects(index, style, own, target, use_size, clip, mask);
  } else {
    DrawContent(index, style, own, target, use_size, style.opacity);
  }
}

void Renderer::DrawContent(size_t index, const SvgStyle& style, const Frame& frame,
                           SvgSurface& target, const UseSize* use_size, double opacity) {
  const SvgKind kind = document_.elements()[index].kind;
  if (IsShape(kind)) {
    DrawShape(index, style, frame, target, opacity);
  } else if (kind == SvgKind::kUse) {
    DrawUse(index, style, frame, target);
  } else if (kind == SvgKind::kGroup || kind == SvgKind::kSwitch || index == 0) {
    DrawChildren(index, style, frame, target);
  } else if (const std::optional<Nested> nested = NestedViewport(index, frame.viewport, use_size)) {
    DrawNested(index, style, frame, target, *nested);
  }
}

void Renderer::DrawChildren(size_t index, const SvgStyle& style, const Frame& frame,
                            SvgSurface& target) {
  const std::span<const SvgElement> elements = document_.elements();
  if (elements[index].kind == SvgKind::kSwitch) {
    if (const std::optional<size_t> child = SwitchChild(index)) {
      Draw(*child, style, frame, target, nullptr);
    }
    return;
  }
  for (size_t child = elements[index].first_child; child != SvgElement::kNone && error_ == nullptr;
       child = elements[child].next_sibling) {
    Draw(child, style, frame, target, nullptr);
  }
}

void Renderer::DrawUse(size_t index, const SvgStyle& style, const Frame& frame,
                       SvgSurface& target) {
  const std::optional<size_t> found = UseTarget(index);
  if (!found) {
    return;
  }
  const UseSize size{.width = Length(index, "width"), .height = Length(index, "height")};
  active_.push_back(index);
  Draw(*found, style, frame, target, &size);
  active_.pop_back();
}

void Renderer::DrawNested(size_t index, const SvgStyle& style, const Frame& frame,
                          SvgSurface& target, const Nested& nested) {
  const Frame inner{.matrix = frame.matrix.Times(nested.matrix), .viewport = nested.viewport};
  if (!IsDrawable(inner.matrix)) {
    return;
  }
  if (style.overflow_visible) {
    DrawChildren(index, style, inner, target);
    return;
  }
  // A layer is only needed to cut off what reaches out of the viewport.
  const Bounds bounds = MeasureChildren(index, style, nested.viewport);
  if (!bounds.paint || error_ != nullptr) {
    return;
  }
  const SvgRect paint = MapRect(nested.matrix, *bounds.paint);
  const SvgRect& rect = nested.rect;
  if (paint.left >= rect.left && paint.top >= rect.top && paint.right <= rect.right &&
      paint.bottom <= rect.bottom) {
    DrawChildren(index, style, inner, target);
    return;
  }
  SvgSurface layer{.area = PixelsOf(MapRect(frame.matrix, rect), target.area)};
  // A surface and the coverage that cuts it.
  const uint64_t count = PixelCount(layer.area);
  if (count == 0 || !Take(count * (sizeof(uint32_t) + 1))) {
    return;
  }
  layer.pixels.resize(count);
  DrawChildren(index, style, inner, layer);
  SvgCoverage cut{.area = layer.area, .values = std::vector<uint8_t>(count)};
  UniteRect(rect, frame.matrix, cut);
  if (Charge(count * 3)) {
    ClipSvgSurface(layer, cut);
    BlendSvgLayer(target, layer, 1);
  }
  Give(count * (sizeof(uint32_t) + 1));
}

void Renderer::UniteRect(const SvgRect& rect, const SvgMatrix& matrix, SvgCoverage& sum) {
  const SvgPath outline = SvgPath::Rect(rect.left, rect.top, rect.width(), rect.height(), 0, 0);
  if (const auto contours = FlattenSvgPath(outline, matrix, kTolerance, kMaxSvgFlatPoints)) {
    UniteSvgCoverage(sum, Rasterize(*contours, SvgFillRule::kNonZero, sum.area));
  }
}

SvgCoverage Renderer::Rasterize(std::span<const SvgContour> contours, SvgFillRule rule,
                                const SvgPixelRect& clip) {
  const double width = clip.width();
  const double height = clip.height();
  double edges = 0;
  for (const SvgContour& contour : contours) {
    if (contour.points.empty()) {
      continue;
    }
    SvgPoint from = contour.points.back();
    for (const SvgPoint to : contour.points) {
      // fmin also takes the size for NaN.
      edges +=
        std::fmin(std::abs(to.x - from.x), width) + std::fmin(std::abs(to.y - from.y), height) + 1;
      from = to;
    }
  }
  if (!Charge(static_cast<uint64_t>(std::fmin(edges * kEdgeWork, 1e18)))) {
    return {};
  }
  SvgCoverage coverage = FillSvgContours(contours, rule, clip);
  if (!Charge(PixelCount(coverage.area) * kCoverageWork)) {
    return {};
  }
  return coverage;
}

void Renderer::Paint(std::span<const SvgContour> contours, SvgFillRule rule, const Fill& fill,
                     SvgSurface& target) {
  const SvgCoverage coverage = Rasterize(contours, rule, target.area);
  const uint64_t weight = fill.gradient ? kGradientWork : 1;
  if (!Charge(PixelCount(coverage.area) * weight)) {
    return;
  }
  if (fill.gradient) {
    BlendSvgGradient(target, coverage, *fill.gradient);
  } else {
    BlendSvgColor(target, coverage, SvgPixel(fill.color, fill.opacity));
  }
}

void Renderer::DrawShape(size_t index, const SvgStyle& style, const Frame& frame,
                         SvgSurface& target, double opacity) {
  if (!style.visible) {
    return;
  }
  const std::span<const SvgPaintStep> steps = style.paint_order;
  if (!HasMarkers(document_.elements()[index].kind, style)) {
    PaintShape(index, style, frame, target, opacity, steps);
    return;
  }
  // Markers can nest, so nothing large of the shape is held while they are drawn.
  const auto markers =
    static_cast<size_t>(std::ranges::find(steps, SvgPaintStep::kMarkers) - steps.begin());
  if (markers > 0) {
    PaintShape(index, style, frame, target, opacity, steps.first(markers));
  }
  DrawMarkers(index, style, frame, target);
  if (markers + 1 < steps.size() && Read(index)) {
    PaintShape(index, style, frame, target, opacity, steps.subspan(markers + 1));
  }
}

void Renderer::PaintShape(size_t index, const SvgStyle& style, const Frame& frame,
                          SvgSurface& target, double opacity, std::span<const SvgPaintStep> steps) {
  const SvgPath path = ShapePath(index, frame.viewport);
  const Bounds bounds = ShapeBounds(path, style, frame.viewport);
  // What is outside costs no more than its bounds.
  if (!bounds.paint || PixelsOf(MapRect(frame.matrix, *bounds.paint), target.area).empty()) {
    return;
  }
  std::optional<Fill> fill;
  if (std::ranges::contains(steps, SvgPaintStep::kFill)) {
    fill =
      ResolvePaint(style.fill, style.color, style.fill_opacity * opacity, *bounds.shape, frame);
  }
  std::optional<Fill> stroke;
  if (std::ranges::contains(steps, SvgPaintStep::kStroke)) {
    stroke =
      ResolvePaint(style.stroke, style.color, style.stroke_opacity * opacity, *bounds.shape, frame);
  }
  if ((!fill && !stroke) || error_ != nullptr) {
    return;
  }
  // Lines are made in user space, where a stroke has its width, then mapped to the pixels.
  const SvgMatrix& m = frame.matrix;
  const double largest = std::hypot(std::hypot(m.a, m.b), std::hypot(m.c, m.d));
  const double tolerance = kTolerance / largest;
  std::optional<std::vector<SvgContour>> contours =
    FlattenSvgPath(path, SvgMatrix{}, tolerance, kMaxSvgFlatPoints);
  if (!contours) {
    Charge(kMaxSvgFlatPoints * kPointWork);
    return;
  }
  if (!Charge(CountPoints(*contours) * kPointWork)) {
    return;
  }
  std::optional<std::vector<SvgContour>> outline;
  if (stroke) {
    SvgStroke line = Stroke(style, frame.viewport);
    if (!line.dashes.empty()) {
      ScaleDashes(index, svg::Length(*contours), line);
    }
    // A dash takes time also if nothing of it is drawn.
    if (!Charge(EstimateDashes(*contours, line.dashes) * kDashWork)) {
      return;
    }
    outline = StrokeSvgContours(*contours, line, tolerance);
    // One that was given up took as long as the largest.
    if (!Charge((outline ? CountPoints(*outline) : kMaxSvgOutlinePoints) * kPointWork)) {
      return;
    }
  }
  for (const SvgPaintStep step : steps) {
    if (step == SvgPaintStep::kFill && fill) {
      MapContours(m, *contours);
      Paint(*contours, style.fill_rule, *fill, target);
    } else if (step == SvgPaintStep::kStroke && outline) {
      MapContours(m, *outline);
      Paint(*outline, SvgFillRule::kNonZero, *stroke, target);
    }
  }
}

uint64_t CountPoints(std::span<const SvgContour> contours) {
  uint64_t count = 0;
  for (const SvgContour& contour : contours) {
    count += contour.points.size();
  }
  return count;
}

uint64_t EstimateDashes(std::span<const SvgContour> contours, std::span<const double> dashes) {
  double sum = 0;
  for (const double dash : dashes) {
    sum += dash;
  }
  if (!(sum > 0)) {
    return 0;
  }
  const double estimate = svg::Length(contours) / sum * static_cast<double>(dashes.size());
  // fmin also takes the limit for NaN.
  return static_cast<uint64_t>(std::fmin(estimate, static_cast<double>(kMaxSvgDashes)));
}

double Length(std::span<const SvgContour> contours) {
  double length = 0;
  for (const SvgContour& contour : contours) {
    if (contour.points.empty()) {
      continue;
    }
    SvgPoint from = contour.closed ? contour.points.back() : contour.points.front();
    for (const SvgPoint to : contour.points) {
      length += std::hypot(to.x - from.x, to.y - from.y);
      from = to;
    }
  }
  return length;
}

}  // namespace svg

namespace {

// What the root says of the size of the document.
struct RootSize {
  std::optional<SvgRect> view_box{};
  double width = 0;  // 0 if it does not say.
  double height = 0;
  // Of percentages within the document.
  svg::Viewport viewport{};
};

RootSize ReadRootSize(const SvgElement& root) {
  RootSize size{.view_box = ParseSvgViewBox(root.Attribute("viewBox"))};
  const auto side = [&root](std::string_view name) {
    const std::optional<SvgLength> length = ParseSvgLength(root.Attribute(name));
    return length && !length->percent && length->value > 0 ? length->value : 0;
  };
  size.width = side("width");
  size.height = side("height");
  if (size.view_box) {
    size.viewport = {.width = size.view_box->width(), .height = size.view_box->height()};
  } else {
    size.viewport = {.width = size.width > 0 ? size.width : svg::kDefaultWidth,
                     .height = size.height > 0 ? size.height : svg::kDefaultHeight};
  }
  return size;
}

}  // namespace

std::expected<SvgSize, Error> MeasureSvg(const SvgDocument& document) {
  const RootSize root = ReadRootSize(document.elements().front());
  SvgSize size{.width = root.width, .height = root.height};
  if (root.view_box && root.view_box->width() > 0 && root.view_box->height() > 0) {
    const double ratio = root.view_box->width() / root.view_box->height();
    if (size.width > 0 && !(size.height > 0)) {
      size.height = size.width / ratio;
    } else if (size.height > 0 && !(size.width > 0)) {
      size.width = size.height * ratio;
    } else if (!(size.width > 0)) {
      size = {.width = root.view_box->width(), .height = root.view_box->height()};
    }
  }
  if (!(size.width > 0) || !(size.height > 0)) {
    svg::Renderer renderer(document, kMinSvgLayerBytes, kMaxSvgWork);
    const svg::Bounds bounds = renderer.MeasureRoot(root.viewport);
    if (renderer.error() != nullptr) {
      return Fail(renderer.error());
    }
    if (bounds.paint) {
      size.width = size.width > 0 ? size.width : bounds.paint->right;
      size.height = size.height > 0 ? size.height : bounds.paint->bottom;
    }
  }
  if (!(size.width > 0) || !(size.height > 0) || !std::isfinite(size.width) ||
      !std::isfinite(size.height)) {
    return Fail("SVG has no size");
  }
  return size;
}

std::expected<std::vector<uint8_t>, Error> DrawSvg(const SvgDocument& document, PixelSize size,
                                                   uint64_t max_work) {
  const uint64_t count = uint64_t{size.width} * size.height;
  if (size.width > kMaxImageSide || size.height > kMaxImageSide || count > kMaxImagePixels) {
    return Fail("SVG: the picture is too large");
  }
  const std::expected<SvgSize, Error> natural = MeasureSvg(document);
  if (!natural) {
    return std::unexpected(natural.error());
  }
  SvgSurface picture{
    .area = {.right = static_cast<int>(size.width), .bottom = static_cast<int>(size.height)},
    .pixels = std::vector<uint32_t>(count)};
  const SvgElement& root = document.elements().front();
  const RootSize said = ReadRootSize(root);
  // The natural size is the viewport of the root, stretched to the size wanted.
  svg::Frame frame{.matrix = {.a = size.width / natural->width, .d = size.height / natural->height},
                   .viewport = said.viewport};
  // The root turns around the middle of the picture, as a box of CSS does.
  const SvgMatrix to_middle{.e = natural->width / 2, .f = natural->height / 2};
  const SvgMatrix from_middle{.e = -to_middle.e, .f = -to_middle.f};
  frame.matrix = frame.matrix.Times(to_middle)
                   .Times(ParseSvgTransform(root.Attribute("transform")))
                   .Times(from_middle);
  bool shown = count > 0;
  if (const std::optional<SvgRect>& view_box = said.view_box) {
    shown = shown && view_box->width() > 0 && view_box->height() > 0;
    if (shown) {
      frame.matrix = frame.matrix.Times(
        SvgViewBoxMatrix(*view_box, {.right = natural->width, .bottom = natural->height},
                         root.Attribute("preserveAspectRatio")));
    }
  }
  if (shown && svg::IsDrawable(frame.matrix)) {
    svg::Renderer renderer(
      document, std::clamp(count * sizeof(uint32_t) * 8, kMinSvgLayerBytes, kMaxSvgLayerBytes),
      max_work + (count * kSvgWorkPerPixel));
    renderer.DrawRoot(frame, picture);
    if (renderer.error() != nullptr) {
      return Fail(renderer.error());
    }
  }
  std::vector<uint8_t> bytes(count * sizeof(uint32_t));
  if (!bytes.empty()) {
    std::memcpy(bytes.data(), picture.pixels.data(), bytes.size());
  }
  return bytes;
}

}  // namespace mimikit
