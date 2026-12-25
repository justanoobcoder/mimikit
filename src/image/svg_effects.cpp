#include "image/svg_renderer_internal.hpp"

namespace mimikit::svg {

void Renderer::DrawWithEffects(size_t index, const SvgStyle& style, const Frame& frame,
                               SvgSurface& target, const UseSize* use_size,
                               std::optional<size_t> clip, std::optional<size_t> mask) {
  // Measuring a shape reads its path once more.
  if (IsShape(document_.elements()[index].kind) && !Read(index)) {
    return;
  }
  // The root has its viewBox in the matrix already.
  const Bounds bounds = index == 0 ? MeasureChildren(index, style, frame.viewport)
                                   : Measure(index, style, frame.viewport, use_size);
  if (!bounds.paint || error_ != nullptr) {
    return;
  }
  SvgSurface layer{.area = PixelsOf(MapRect(frame.matrix, *bounds.paint), target.area)};
  if (layer.area.empty()) {
    return;
  }
  const uint64_t count = PixelCount(layer.area);
  SvgCoverage clipped;
  // A clip path or mask that is in itself is not followed again.
  if (clip && !Active(*clip)) {
    clipped = ClipCoverage(*clip, bounds.shape, frame, layer.area);
    if (error_ != nullptr ||
        std::ranges::all_of(clipped.values, [](uint8_t v) { return v == 0; })) {
      Give(clipped.values.size());
      return;
    }
  }
  if (Take(count * sizeof(uint32_t))) {
    layer.pixels.resize(count);
    DrawContent(index, style, frame, layer, use_size, 1);
    if (!clipped.values.empty() && Charge(count)) {
      ClipSvgSurface(layer, clipped);
    }
    if (mask && !Active(*mask) && error_ == nullptr) {
      ApplyMask(*mask, bounds.shape, frame, layer);
    }
    if (Charge(count)) {
      BlendSvgLayer(target, layer, style.opacity);
    }
    Give(count * sizeof(uint32_t));
  }
  Give(clipped.values.size());
}

SvgCoverage Renderer::ClipCoverage(size_t clip, const std::optional<SvgRect>& box,
                                   const Frame& frame, const SvgPixelRect& area) {
  const Level level(*this);
  SvgCoverage sum{.area = area};
  const uint64_t count = PixelCount(area);
  if (error_ != nullptr || !Take(count)) {
    return sum;
  }
  sum.values.resize(count);
  if (!Visit(clip)) {
    return sum;
  }
  const SvgElement& element = document_.elements()[clip];
  Frame inner{.matrix = frame.matrix.Times(ParseSvgTransform(element.Attribute("transform"))),
              .viewport = frame.viewport};
  if (element.Attribute("clipPathUnits") == "objectBoundingBox") {
    if (!box) {
      return sum;
    }
    inner.matrix = inner.matrix.Times(BoxMatrix(*box));
    inner.viewport = {.width = 1, .height = 1};
  }
  const SvgStyle style = StyleInPlace(clip);
  active_.push_back(clip);
  if (IsDrawable(inner.matrix)) {
    for (size_t child = element.first_child; child != SvgElement::kNone && error_ == nullptr;
         child = document_.elements()[child].next_sibling) {
      AddClipShape(child, style, inner, sum);
    }
  }
  // The clip path of a clip path cuts all of it.
  const std::optional<size_t> outer = Reference(style.clip_path, SvgKind::kClipPath);
  if (outer && !Active(*outer) && error_ == nullptr) {
    const SvgCoverage cut = ClipCoverage(*outer, box, frame, area);
    if (error_ == nullptr && Charge(count)) {
      IntersectSvgCoverage(sum, cut);
    }
    Give(cut.values.size());
  }
  active_.pop_back();
  return sum;
}

void Renderer::AddClipShape(size_t index, const SvgStyle& parent, const Frame& frame,
                            SvgCoverage& sum) {
  if (!Visit(index)) {
    return;
  }
  const SvgKind kind = document_.elements()[index].kind;
  if ((!IsShape(kind) && kind != SvgKind::kUse) || !ConditionsHold(document_.elements()[index])) {
    return;
  }
  const SvgStyle style = Style(parent, index);
  if (!style.shown) {
    return;
  }
  const Frame own{.matrix = frame.matrix.Times(LocalMatrix(index, frame.viewport)),
                  .viewport = frame.viewport};
  if (IsShape(kind)) {
    UniteClipShape(index, style, own, sum);
    return;
  }
  // A <use> in a clip path may only point to a shape.
  const std::optional<size_t> target = UseTarget(index);
  if (!target || !IsShape(document_.elements()[*target].kind) ||
      !ConditionsHold(document_.elements()[*target]) || !Visit(*target)) {
    return;
  }
  const SvgStyle used = Style(style, *target);
  if (!used.shown) {
    return;
  }
  const Frame shape{.matrix = own.matrix.Times(LocalMatrix(*target, frame.viewport)),
                    .viewport = frame.viewport};
  const std::optional<size_t> clip = Reference(style.clip_path, SvgKind::kClipPath);
  if (!clip || Active(*clip)) {
    UniteClipShape(*target, used, shape, sum);
    return;
  }
  // The clip path of the <use> cuts what it draws.
  const uint64_t count = PixelCount(sum.area);
  if (!Take(count)) {
    return;
  }
  SvgCoverage drawn{.area = sum.area, .values = std::vector<uint8_t>(count)};
  UniteClipShape(*target, used, shape, drawn);
  const Bounds bounds = ShapeBounds(ShapePath(*target, frame.viewport), used, frame.viewport);
  std::optional<SvgRect> box;
  Unite(box, bounds.shape, LocalMatrix(*target, frame.viewport));
  const SvgCoverage cut = ClipCoverage(*clip, box, own, sum.area);
  if (error_ == nullptr && Charge(count * 2)) {
    IntersectSvgCoverage(drawn, cut);
    UniteSvgCoverage(sum, drawn);
  }
  Give(cut.values.size() + count);
}

void Renderer::UniteClipShape(size_t index, const SvgStyle& style, const Frame& frame,
                              SvgCoverage& sum) {
  if (!style.visible || !IsDrawable(frame.matrix)) {
    return;
  }
  SvgCoverage shape;
  std::optional<SvgRect> box;
  // A clip path of the shape goes on from here, so nothing large of this one is kept for that: the
  // chain can be long, and each link draw the same long path.
  {
    const SvgPath path = ShapePath(index, frame.viewport);
    const Bounds bounds = ShapeBounds(path, style, frame.viewport);
    if (!bounds.shape || PixelsOf(MapRect(frame.matrix, *bounds.shape), sum.area).empty()) {
      return;
    }
    const auto contours = FlattenSvgPath(path, frame.matrix, kTolerance, kMaxSvgFlatPoints);
    if (!contours) {
      Charge(kMaxSvgFlatPoints * kPointWork);
      return;
    }
    if (!Charge(CountPoints(*contours) * kPointWork)) {
      return;
    }
    shape = Rasterize(*contours, style.clip_rule, sum.area);
    box = bounds.shape;
  }
  const std::optional<size_t> clip = Reference(style.clip_path, SvgKind::kClipPath);
  if (clip && !Active(*clip) && !shape.area.empty() && Take(shape.values.size())) {
    const SvgCoverage cut = ClipCoverage(*clip, box, frame, shape.area);
    if (error_ == nullptr && Charge(PixelCount(shape.area))) {
      IntersectSvgCoverage(shape, cut);
    }
    Give(cut.values.size() + shape.values.size());
  }
  if (error_ == nullptr && Charge(PixelCount(shape.area))) {
    UniteSvgCoverage(sum, shape);
  }
}

void Renderer::ApplyMask(size_t mask, const std::optional<SvgRect>& box, const Frame& frame,
                         SvgSurface& target) {
  const Level level(*this);
  if (error_ != nullptr || !Visit(mask)) {
    return;
  }
  // A surface and the coverage of the region.
  const uint64_t count = PixelCount(target.area);
  if (!Take(count * (sizeof(uint32_t) + 1))) {
    return;
  }
  SvgSurface drawn{.area = target.area, .pixels = std::vector<uint32_t>(count)};
  const SvgElement& element = document_.elements()[mask];
  const bool box_region = element.Attribute("maskUnits") != "userSpaceOnUse";
  const bool box_content = element.Attribute("maskContentUnits") == "objectBoundingBox";
  const SvgStyle style = StyleInPlace(mask);
  // What the mask shows is within its region.
  SvgCoverage region{.area = target.area, .values = std::vector<uint8_t>(count)};
  if (box || (!box_region && !box_content)) {
    const Viewport units = box_region ? Viewport{.width = 1, .height = 1} : frame.viewport;
    const auto length = [&](std::string_view name, double otherwise, Axis axis) {
      const SvgLength given = ParseSvgLength(element.Attribute(name))
                                .value_or(SvgLength{.value = otherwise, .percent = true});
      return units.Resolve(given, axis);
    };
    double x = length("x", -10, Axis::kX);
    double y = length("y", -10, Axis::kY);
    double width = length("width", 120, Axis::kX);
    double height = length("height", 120, Axis::kY);
    if (box_region) {
      x = box->left + (x * box->width());
      y = box->top + (y * box->height());
      width *= box->width();
      height *= box->height();
    }
    UniteRect({.left = x, .top = y, .right = x + width, .bottom = y + height}, frame.matrix,
              region);
    Frame inner = frame;
    if (box_content) {
      inner.matrix = inner.matrix.Times(BoxMatrix(*box));
      inner.viewport = {.width = 1, .height = 1};
    }
    active_.push_back(mask);
    if (IsDrawable(inner.matrix)) {
      DrawChildren(mask, style, inner, drawn);
    }
    const std::optional<size_t> clip = Reference(style.clip_path, SvgKind::kClipPath);
    if (clip && !Active(*clip) && error_ == nullptr) {
      const SvgCoverage cut = ClipCoverage(*clip, box, frame, target.area);
      if (error_ == nullptr && Charge(count)) {
        IntersectSvgCoverage(region, cut);
      }
      Give(cut.values.size());
    }
    const std::optional<size_t> outer = Reference(style.mask, SvgKind::kMask);
    if (outer && !Active(*outer) && error_ == nullptr) {
      ApplyMask(*outer, box, frame, drawn);
    }
    active_.pop_back();
  }
  if (error_ == nullptr && Charge(count * 4)) {
    ClipSvgSurface(drawn, region);
    MaskSvgSurface(target, drawn, style.mask_alpha);
  }
  Give(count * (sizeof(uint32_t) + 1));
}

}  // namespace mimikit::svg
