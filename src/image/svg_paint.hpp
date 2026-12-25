#ifndef MIMIKIT_IMAGE_SVG_PAINT_HPP_
#define MIMIKIT_IMAGE_SVG_PAINT_HPP_

// The pixels of the SVG renderer: surfaces, gradients and compositing. A pixel is four bytes of
// premultiplied RGBA, in that order in memory.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "image/svg_path.hpp"
#include "image/svg_raster.hpp"
#include "image/svg_values.hpp"

namespace mimikit {

struct SvgSurface {
  SvgPixelRect area{};  // Where its pixels are in the picture.
  std::vector<uint32_t> pixels{};

  uint32_t* At(int x, int y) {
    return pixels.data() + (static_cast<size_t>(y - area.top) * static_cast<size_t>(area.width())) +
           static_cast<size_t>(x - area.left);
  }
};

// Returns the pixel of a color whose alpha is multiplied by `opacity`.
uint32_t SvgPixel(const SvgColor& color, double opacity);

enum class SvgSpread : uint8_t { kPad, kReflect, kRepeat };

struct SvgStop {
  double offset = 0;  // From 0 to 1, never less than that of the stop before.
  SvgColor color{};   // With the opacity of the stop in its alpha.
};

struct SvgGradient {
  static constexpr size_t kColors = 1024;

  // Fills `colors` from stops, of which there is at least one, each alpha multiplied by `opacity`.
  void SetStops(std::span<const SvgStop> stops, double opacity);

  bool radial = false;
  SvgSpread spread = SvgSpread::kPad;
  // Maps a point of the picture into the space in which the gradient is given.
  SvgMatrix to_gradient{};
  // A linear gradient goes from `from` to `to`, a radial one from the circle around `from` with
  // `from_radius` to that around `to` with `to_radius`.
  SvgPoint from{};
  SvgPoint to{};
  double from_radius = 0;
  double to_radius = 0;
  std::array<uint32_t, kColors> colors{};
};

// These draw over `target` where `coverage`, whose area lies within that of the target, says.
void BlendSvgColor(SvgSurface& target, const SvgCoverage& coverage, uint32_t pixel);
void BlendSvgGradient(SvgSurface& target, const SvgCoverage& coverage, const SvgGradient& gradient);

// Draws `layer`, whose area lies within that of the target, over it.
void BlendSvgLayer(SvgSurface& target, const SvgSurface& layer, double opacity);

// Multiplies each pixel by the coverage at its place. Both have the same area.
void ClipSvgSurface(SvgSurface& target, const SvgCoverage& coverage);

// Multiplies each pixel by the luminance, or the alpha, of the pixel of `mask` at its place. Both
// have the same area.
void MaskSvgSurface(SvgSurface& target, const SvgSurface& mask, bool alpha);

// Adds `shape`, whose area lies within that of `sum`, to what `sum` covers.
void UniteSvgCoverage(SvgCoverage& sum, const SvgCoverage& shape);
// Multiplies what `coverage` covers by what `by`, of the same area, covers.
void IntersectSvgCoverage(SvgCoverage& coverage, const SvgCoverage& by);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_PAINT_HPP_
