#ifndef MIMIKIT_IMAGE_SVG_RENDERER_INTERNAL_HPP_
#define MIMIKIT_IMAGE_SVG_RENDERER_INTERNAL_HPP_

// What the files of the SVG renderer share: svg_renderer.cpp walks the elements and draws shapes,
// svg_effects.cpp draws layers, clip paths and masks, svg_markers.cpp draws markers,
// svg_gradient.cpp reads gradients.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "image/svg_document.hpp"
#include "image/svg_paint.hpp"
#include "image/svg_path.hpp"
#include "image/svg_raster.hpp"
#include "image/svg_renderer.hpp"
#include "image/svg_style.hpp"
#include "image/svg_values.hpp"

// A namespace of its own, as names such as Renderer are taken in mimikit.
namespace mimikit::svg {

// What a step costs, in the units of kMaxSvgWork.
constexpr uint64_t kElementWork = 256;    // To find, style and set up an element.
constexpr uint64_t kByteWork = 8;         // A byte of a value that is parsed.
constexpr uint64_t kDeclarationWork = 1;  // A declaration of a style sheet applied.
constexpr uint64_t kPointWork = 16;       // A point of a flattened path or outline.
constexpr uint64_t kDashWork = 32;        // A dash or gap of a dashed line.
constexpr uint64_t kEdgeWork = 4;         // A row or column that an edge goes through.
constexpr uint64_t kCoverageWork = 2;     // A pixel of an area that is rasterized.
constexpr uint64_t kGradientWork = 3;     // A pixel of a gradient.

// How far in pixels the lines of a curve may be from it.
constexpr double kTolerance = 0.1;
// The gradients that a gradient takes from through `href`.
constexpr size_t kMaxGradientLinks = kMaxSvgNesting;
// The viewport of percentages for a document that says nothing of its size.
constexpr double kDefaultWidth = 300;
constexpr double kDefaultHeight = 150;

enum class Axis : uint8_t { kX, kY, kOther };

struct Viewport {
  double width = kDefaultWidth;
  double height = kDefaultHeight;

  bool operator==(const Viewport&) const = default;

  double Resolve(const SvgLength& length, Axis axis) const {
    if (!length.percent) {
      return length.value;
    }
    double whole = 0;
    switch (axis) {
      case Axis::kX:
        whole = width;
        break;
      case Axis::kY:
        whole = height;
        break;
      case Axis::kOther:
        whole = std::hypot(width, height) / std::numbers::sqrt2;
        break;
    }
    return length.value / 100 * whole;
  }
};

// Where an element is drawn.
struct Frame {
  SvgMatrix matrix{};  // From its user space to the pixels.
  Viewport viewport{};
};

// The `width` and `height` of a <use> for the <svg> or <symbol> that it draws.
struct UseSize {
  std::optional<SvgLength> width{};
  std::optional<SvgLength> height{};
};

// The bounds of what an element draws, in its user space: of the shapes, which is the bounding box
// of SVG, and of the paint, with strokes.
struct Bounds {
  std::optional<SvgRect> shape{};
  std::optional<SvgRect> paint{};
};

// The attributes of the gradients of a chain, each from the first that has it.
struct GradientSource {
  bool user_space = false;
  bool has_units = false;
  std::optional<SvgSpread> spread{};
  std::optional<SvgMatrix> transform{};
  // x1, y1, x2, y2 of a linear gradient; cx, cy, r, fx, fy, fr of a radial one.
  std::array<std::optional<SvgLength>, 6> lengths{};
  std::optional<size_t> stops{};  // The gradient that has them.
};

// What a shape is painted with.
struct Fill {
  SvgColor color{};
  std::optional<SvgGradient> gradient{};
  double opacity = 1;
};

// Grows `sum` to hold `rect` as mapped by `matrix`.
void Unite(std::optional<SvgRect>& sum, const std::optional<SvgRect>& rect,
           const SvgMatrix& matrix);

// Returns the pixels that `rect` touches within `clip`.
SvgPixelRect PixelsOf(const SvgRect& rect, const SvgPixelRect& clip);
uint64_t PixelCount(const SvgPixelRect& area);
// Returns the matrix of the units of a bounding box: from (0, 0) to (1, 1) over `box`.
inline SvgMatrix BoxMatrix(const SvgRect& box) {
  return {.a = box.width(), .d = box.height(), .e = box.left, .f = box.top};
}
// Returns whether a matrix maps to the pixels with finite numbers and keeps an area.
bool IsDrawable(const SvgMatrix& matrix);
bool IsShape(SvgKind kind);
bool IsContainer(SvgKind kind);
// Returns whether an element may be drawn by its `systemLanguage` and `requiredExtensions`. No
// extension is known, and an empty attribute holds for nothing.
bool ConditionsHold(const SvgElement& element);
// Returns whether a shape may have markers to draw.
bool HasMarkers(SvgKind kind, const SvgStyle& style);
uint64_t CountPoints(std::span<const SvgContour> contours);
// Returns the length of all the lines, with those that close a contour.
double Length(std::span<const SvgContour> contours);
// Returns about how many dashes and gaps the lines are cut into, at most kMaxSvgDashes.
uint64_t EstimateDashes(std::span<const SvgContour> contours, std::span<const double> dashes);
// Returns the bounds of the shape of `path` and of its paint.
Bounds ShapeBounds(const SvgPath& path, const SvgStyle& style, const Viewport& viewport);

class Renderer {
 public:
  Renderer(const SvgDocument& document, uint64_t layer_bytes, uint64_t max_work)
      : document_(document), layer_bytes_left_(layer_bytes), max_work_(max_work) {}

  const char* error() const { return error_; }

  // Draws the children of the root.
  void DrawRoot(const Frame& frame, SvgSurface& target);
  // Returns the bounds of the root's children.
  Bounds MeasureRoot(const Viewport& viewport);
  // Returns the style of the root.
  SvgStyle RootStyle() { return Style(SvgStyle{}, 0); }

 private:
  // Counts one level of nesting for as long as it lives.
  class Level {
   public:
    explicit Level(Renderer& renderer) : renderer_(renderer) {
      if (++renderer_.depth_ > kMaxSvgNesting) {
        renderer_.SetError("SVG: the drawing is nested too deeply");
      }
    }
    Level(const Level&) = delete;
    Level& operator=(const Level&) = delete;
    ~Level() { --renderer_.depth_; }

   private:
    Renderer& renderer_;
  };

  // Keeps the first error. All drawing stops after it.
  void SetError(const char* error) {
    if (error_ == nullptr) {
      error_ = error;
    }
  }

  // Returns false, with the error set, once there was too much work.
  bool Charge(uint64_t work) {
    work_ += std::min(work, max_work_ + 1);
    if (work_ > max_work_) {
      SetError("SVG: the drawing takes too long");
    }
    return error_ == nullptr;
  }

  // Counts an element that is drawn, or whose shape cuts. Returns false once there was too much of
  // anything.
  bool Visit(size_t index);
  // Charges for the attributes of an element, without counting it: to measure it, or to take from a
  // gradient that many shapes share.
  bool Read(size_t index);
  SvgStyle Style(const SvgStyle& parent, size_t index);
  // Returns the style that an element has where it stands in the document.
  SvgStyle StyleInPlace(size_t index);

  std::optional<size_t> Reference(std::optional<std::string_view> id, SvgKind kind);
  // Returns what a <use> draws: nothing for a reference to what cannot be drawn, or back to it.
  std::optional<size_t> UseTarget(size_t use) const;

  std::optional<SvgLength> Length(size_t index, std::string_view name) const {
    return ParseSvgLength(document_.elements()[index].Attribute(name));
  }
  double Coordinate(size_t index, std::string_view name, const Viewport& viewport,
                    Axis axis) const {
    return viewport.Resolve(Length(index, name).value_or(SvgLength{}), axis);
  }
  // Returns the child that a <switch> draws: the first that can be drawn and whose conditions hold.
  std::optional<size_t> SwitchChild(size_t index);
  // Returns the transform of an element, with the x and y of a <use>.
  SvgMatrix LocalMatrix(size_t index, const Viewport& viewport) const;
  SvgPath ShapePath(size_t index, const Viewport& viewport) const;
  SvgStroke Stroke(const SvgStyle& style, const Viewport& viewport);
  // Turns the dashes of a shape, given in the units of its pathLength, into those of its `length`.
  void ScaleDashes(size_t index, double length, SvgStroke& stroke) const;

  // The viewport of a nested <svg>, a <symbol> or a <marker>: where it is in the user space of its
  // parent, and the frame of its children within that. Nothing if it shows nothing.
  struct Nested {
    SvgRect rect{};
    SvgMatrix matrix{};  // From the children to the parent.
    Viewport viewport{};
  };
  std::optional<Nested> NestedViewport(size_t index, const Viewport& viewport,
                                       const UseSize* use_size) const;
  // Returns the viewport of an element with a `viewBox` that is put into a rectangle.
  std::optional<Nested> FitViewBox(size_t index, double x, double y, double width,
                                   double height) const;

  // Returns the bounds of an element in its own user space, without its transform.
  Bounds Measure(size_t index, const SvgStyle& style, const Viewport& viewport,
                 const UseSize* use_size);
  // Returns the bounds of the children, or of the one that a <switch> draws.
  Bounds MeasureChildren(size_t index, const SvgStyle& style, const Viewport& viewport);
  // Returns the bounds of a child or target in the user space of its parent.
  void MeasureInto(Bounds& sum, size_t index, const SvgStyle& parent, const Viewport& viewport,
                   const UseSize* use_size);

  // Draws an element with what it says of its own. `use_size` is given for the target of a <use>.
  void Draw(size_t index, const SvgStyle& parent, const Frame& frame, SvgSurface& target,
            const UseSize* use_size);
  void DrawWithEffects(size_t index, const SvgStyle& style, const Frame& frame, SvgSurface& target,
                       const UseSize* use_size, std::optional<size_t> clip,
                       std::optional<size_t> mask);
  void DrawContent(size_t index, const SvgStyle& style, const Frame& frame, SvgSurface& target,
                   const UseSize* use_size, double opacity);
  // Draws the children, or the one of a <switch>.
  void DrawChildren(size_t index, const SvgStyle& style, const Frame& frame, SvgSurface& target);
  void DrawUse(size_t index, const SvgStyle& style, const Frame& frame, SvgSurface& target);
  void DrawNested(size_t index, const SvgStyle& style, const Frame& frame, SvgSurface& target,
                  const Nested& nested);

  void DrawShape(size_t index, const SvgStyle& style, const Frame& frame, SvgSurface& target,
                 double opacity);
  // Draws the fill and the stroke, if they are among `steps`, in that order.
  void PaintShape(size_t index, const SvgStyle& style, const Frame& frame, SvgSurface& target,
                  double opacity, std::span<const SvgPaintStep> steps);

  // A <marker> for one shape.
  struct Marker {
    size_t index = 0;
    SvgStyle style{};
    Nested nested{};
    SvgMatrix matrix{};             // From `nested` to the vertex as origin, but not turned.
    std::optional<double> angle{};  // Nothing to turn as the path does.
    bool reverse_start = false;     // Whether it looks back at the start of the path.
  };
  std::optional<Marker> ResolveMarker(std::optional<std::string_view> id, const SvgStyle& shape,
                                      const Viewport& viewport);
  // Calls `use` for each marker of a shape with the matrix to the user space of the shape.
  template <typename Use>
  void ForEachMarker(size_t index, const SvgStyle& style, const Viewport& viewport, Use use);
  // Grows the bounds of the paint of a shape by its markers.
  void MeasureMarkers(size_t index, const SvgStyle& style, const Viewport& viewport,
                      Bounds& bounds);
  void DrawMarkers(size_t index, const SvgStyle& style, const Frame& frame, SvgSurface& target);

  // Returns what `paint` paints a shape with, whose bounding box is `box`; nothing for none.
  std::optional<Fill> ResolvePaint(const SvgPaint& paint, const SvgColor& current, double opacity,
                                   const SvgRect& box, const Frame& frame);
  // Returns false for a gradient that is not to be used, for which the fallback is painted.
  bool ResolveGradient(size_t index, const SvgRect& box, const Frame& frame,
                       std::optional<Fill>& fill, double opacity);
  GradientSource ReadGradient(size_t index);
  std::vector<SvgStop> ReadStops(size_t gradient);
  // Adds to `sum` what `rect`, as mapped by `matrix`, covers of its area.
  void UniteRect(const SvgRect& rect, const SvgMatrix& matrix, SvgCoverage& sum);
  // Rasterizes contours, given in pixels, within `clip`, and counts the work.
  SvgCoverage Rasterize(std::span<const SvgContour> contours, SvgFillRule rule,
                        const SvgPixelRect& clip);
  void Paint(std::span<const SvgContour> contours, SvgFillRule rule, const Fill& fill,
             SvgSurface& target);

  // Buffers that are held while more is drawn count against a budget: layers, masks, coverage of
  // the size of one, and the vertices of a line with markers. Not counted are the lines and
  // coverage of the one shape being rasterized.
  bool Take(uint64_t bytes) {
    if (bytes > layer_bytes_left_) {
      SetError("SVG: the layers take too much memory");
      return false;
    }
    layer_bytes_left_ -= bytes;
    return Charge(bytes);
  }
  void Give(uint64_t bytes) { layer_bytes_left_ += bytes; }

  // Whether an element is in `active_`, so must not be entered again.
  bool Active(size_t index) const { return std::ranges::find(active_, index) != active_.end(); }

  // Returns what a clip path covers of `area`, for an element with the bounding box `box` in
  // `frame`. The values are as large as the area, and taken from the budget.
  SvgCoverage ClipCoverage(size_t clip, const std::optional<SvgRect>& box, const Frame& frame,
                           const SvgPixelRect& area);
  void AddClipShape(size_t index, const SvgStyle& parent, const Frame& frame, SvgCoverage& sum);
  // Adds to `sum` what a shape in a clip path covers of its area, cut by the clip path of the shape
  // itself.
  void UniteClipShape(size_t index, const SvgStyle& style, const Frame& frame, SvgCoverage& sum);
  // Multiplies `target` by what a mask shows.
  void ApplyMask(size_t mask, const std::optional<SvgRect>& box, const Frame& frame,
                 SvgSurface& target);

  struct Measured {
    Viewport viewport{};
    Bounds bounds{};
  };

  const SvgDocument& document_;
  std::unordered_map<size_t, Measured> measured_;  // What MeasureChildren returned.
  uint64_t layer_bytes_left_;
  uint64_t max_work_;
  uint64_t work_ = 0;
  size_t visits_ = 0;
  int depth_ = 0;
  const char* error_ = nullptr;
  std::vector<size_t> active_;  // The <use>, clip paths, masks and markers being drawn.
};

}  // namespace mimikit::svg

#endif  // MIMIKIT_IMAGE_SVG_RENDERER_INTERNAL_HPP_
