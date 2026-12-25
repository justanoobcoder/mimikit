#include "image/svg_paint.hpp"

#include <algorithm>
#include <bit>
#include <cmath>

namespace mimikit {
namespace {

using Channels = std::array<uint8_t, 4>;

// Returns `value` / 255, rounded, for a product of two bytes.
constexpr uint32_t Div255(uint32_t value) {
  value += 128;
  return (value + (value >> 8)) >> 8;
}

// Multiplies all four channels by `factor` / 255, two at a time.
constexpr uint32_t Scale(uint32_t pixel, uint32_t factor) {
  constexpr uint32_t kPairs = 0x00FF00FF;
  uint32_t even = ((pixel & kPairs) * factor) + 0x00800080;
  uint32_t odd = (((pixel >> 8) & kPairs) * factor) + 0x00800080;
  even = ((even + ((even >> 8) & kPairs)) >> 8) & kPairs;
  odd = (odd + ((odd >> 8) & kPairs)) & ~kPairs;
  return even | odd;
}

uint32_t Alpha(uint32_t pixel) { return std::bit_cast<Channels>(pixel)[3]; }

// Puts `source` over `target`. No channel can overflow, as both are premultiplied.
void Over(uint32_t& target, uint32_t source) {
  target = source + Scale(target, 255 - Alpha(source));
}

uint8_t ToByte(double fraction) {
  return static_cast<uint8_t>(std::lround(std::clamp(fraction, 0.0, 1.0) * 255));
}

// Returns the index of the color at `t` of a gradient.
size_t ColorIndex(double t, SvgSpread spread) {
  switch (spread) {
    case SvgSpread::kPad:
      break;
    case SvgSpread::kRepeat:
      t -= std::floor(t);
      break;
    case SvgSpread::kReflect:
      t = std::abs(t - (2 * std::floor((t + 1) / 2)));
      break;
  }
  // Also for NaN, which comes of numbers that are too large.
  if (!(t > 0)) {
    return 0;
  }
  // NOLINTNEXTLINE(bugprone-incorrect-roundings): std::lround is a call for each pixel.
  return t < 1 ? static_cast<size_t>((t * (SvgGradient::kColors - 1)) + 0.5)
               : SvgGradient::kColors - 1;
}

// Calls `color_at(x)` for each covered pixel of a row, to put it over the target.
template <typename ColorAt>
void BlendRow(uint32_t* out, const uint8_t* coverage, int width, ColorAt color_at) {
  for (int x = 0; x < width; ++x) {
    const uint32_t covered = coverage[x];
    if (covered == 255) {
      Over(out[x], color_at(x));
    } else if (covered != 0) {
      Over(out[x], Scale(color_at(x), covered));
    }
  }
}

}  // namespace

uint32_t SvgPixel(const SvgColor& color, double opacity) {
  const uint32_t alpha = ToByte(color.a * opacity);
  return std::bit_cast<uint32_t>(Channels{
    static_cast<uint8_t>(Div255(color.r * alpha)), static_cast<uint8_t>(Div255(color.g * alpha)),
    static_cast<uint8_t>(Div255(color.b * alpha)), static_cast<uint8_t>(alpha)});
}

void SvgGradient::SetStops(std::span<const SvgStop> stops, double opacity) {
  // The color and the alpha of a stop, each channel in 1/65536, rounded up by half.
  using Mixed = std::array<int32_t, 4>;
  const auto mixed = [opacity](const SvgColor& color) {
    const auto wide = [](uint8_t value) { return (int32_t{value} << 16) + 0x8000; };
    return Mixed{wide(color.r), wide(color.g), wide(color.b), wide(ToByte(color.a * opacity))};
  };
  // The first color whose place in the gradient is at or after `offset`.
  const auto index = [](double offset) {
    return static_cast<size_t>(std::ceil(offset * (kColors - 1)));
  };
  // The colors are mixed before they are multiplied by the alpha, as browsers do.
  const auto pixel = [](const Mixed& value) {
    const Channels opaque{static_cast<uint8_t>(value[0] >> 16),
                          static_cast<uint8_t>(value[1] >> 16),
                          static_cast<uint8_t>(value[2] >> 16), 255};
    return Scale(std::bit_cast<uint32_t>(opaque), static_cast<uint32_t>(value[3] >> 16));
  };
  size_t i = 0;
  for (const size_t end = index(stops.front().offset); i < end; ++i) {
    colors[i] = pixel(mixed(stops.front().color));
  }
  for (size_t next = 1; next < stops.size(); ++next) {
    const size_t end = index(stops[next].offset);
    if (i >= end) {
      continue;
    }
    const SvgStop& before = stops[next - 1];
    // Not 0, as there is a color between the two.
    const double span = (stops[next].offset - before.offset) * (kColors - 1);
    const double first = static_cast<double>(i) - (before.offset * (kColors - 1));
    Mixed value = mixed(before.color);
    const Mixed to = mixed(stops[next].color);
    Mixed step{};
    for (size_t c = 0; c < value.size(); ++c) {
      // For a span of less than one color, the step is not used twice.
      const double per_color = (to[c] - value[c]) / std::max(span, 1.0);
      value[c] += static_cast<int32_t>((to[c] - value[c]) * std::min(first / span, 1.0));
      step[c] = static_cast<int32_t>(per_color);
    }
    for (; i < end; ++i) {
      colors[i] = pixel(value);
      for (size_t c = 0; c < value.size(); ++c) {
        value[c] += step[c];
      }
    }
  }
  for (; i < colors.size(); ++i) {
    colors[i] = pixel(mixed(stops.back().color));
  }
}

void BlendSvgColor(SvgSurface& target, const SvgCoverage& coverage, uint32_t pixel) {
  const SvgPixelRect& area = coverage.area;
  if (area.empty() || Alpha(pixel) == 0) {
    return;
  }
  const bool opaque = Alpha(pixel) == 255;
  const uint8_t* values = coverage.values.data();
  for (int y = area.top; y < area.bottom; ++y, values += area.width()) {
    uint32_t* out = target.At(area.left, y);
    for (int x = 0; x < area.width(); ++x) {
      const uint32_t covered = values[x];
      if (covered == 255 && opaque) {
        out[x] = pixel;
      } else if (covered != 0) {
        Over(out[x], Scale(pixel, covered));
      }
    }
  }
}

void BlendSvgGradient(SvgSurface& target, const SvgCoverage& coverage,
                      const SvgGradient& gradient) {
  const SvgPixelRect& area = coverage.area;
  if (area.empty()) {
    return;
  }
  const SvgMatrix& m = gradient.to_gradient;
  const SvgPoint d{gradient.to.x - gradient.from.x, gradient.to.y - gradient.from.y};
  const double length = (d.x * d.x) + (d.y * d.y);
  const double dr = gradient.to_radius - gradient.from_radius;
  const double a = length - (dr * dr);  // Of the quadratic of a radial gradient.
  const uint8_t* values = coverage.values.data();
  for (int y = area.top; y < area.bottom; ++y, values += area.width()) {
    uint32_t* out = target.At(area.left, y);
    // The point of the first pixel's center, from `from`; each pixel to the right adds (a, b).
    SvgPoint start = m.Map({area.left + 0.5, y + 0.5});
    start = {start.x - gradient.from.x, start.y - gradient.from.y};
    if (!gradient.radial) {
      const double t = ((start.x * d.x) + (start.y * d.y)) / length;
      const double step = ((m.a * d.x) + (m.b * d.y)) / length;
      BlendRow(out, values, area.width(),
               [&](int x) { return gradient.colors[ColorIndex(t + (step * x), gradient.spread)]; });
      continue;
    }
    BlendRow(out, values, area.width(), [&](int x) -> uint32_t {
      // The circle of `t` goes through the point q if a t^2 - 2 b t + c = 0.
      const SvgPoint q{start.x + (m.a * x), start.y + (m.b * x)};
      const double b = (q.x * d.x) + (q.y * d.y) + (gradient.from_radius * dr);
      const double c = (q.x * q.x) + (q.y * q.y) - (gradient.from_radius * gradient.from_radius);
      double t = 0;
      if (std::abs(a) <= 1e-9 * (length + (dr * dr))) {
        if (b == 0) {
          return 0;
        }
        t = c / (2 * b);
        if (gradient.from_radius + (t * dr) < 0) {
          return 0;
        }
      } else {
        const double discriminant = (b * b) - (a * c);
        if (discriminant < 0) {
          return 0;
        }
        const double root = std::sqrt(discriminant);
        // The largest t whose circle has a radius.
        const double high = (b + std::copysign(root, a)) / a;
        const double low = (b - std::copysign(root, a)) / a;
        t = gradient.from_radius + (high * dr) >= 0 ? high : low;
        if (gradient.from_radius + (t * dr) < 0) {
          return 0;
        }
      }
      return gradient.colors[ColorIndex(t, gradient.spread)];
    });
  }
}

void BlendSvgLayer(SvgSurface& target, const SvgSurface& layer, double opacity) {
  const SvgPixelRect& area = layer.area;
  const uint32_t factor = ToByte(opacity);
  if (area.empty() || factor == 0) {
    return;
  }
  const uint32_t* in = layer.pixels.data();
  for (int y = area.top; y < area.bottom; ++y) {
    uint32_t* out = target.At(area.left, y);
    for (int x = 0; x < area.width(); ++x, ++in) {
      if (*in != 0) {
        Over(out[x], factor == 255 ? *in : Scale(*in, factor));
      }
    }
  }
}

void ClipSvgSurface(SvgSurface& target, const SvgCoverage& coverage) {
  for (size_t i = 0; i < target.pixels.size(); ++i) {
    const uint32_t covered = coverage.values[i];
    if (covered != 255) {
      target.pixels[i] = Scale(target.pixels[i], covered);
    }
  }
}

void MaskSvgSurface(SvgSurface& target, const SvgSurface& mask, bool alpha) {
  for (size_t i = 0; i < target.pixels.size(); ++i) {
    const auto [r, g, b, a] = std::bit_cast<Channels>(mask.pixels[i]);
    // .2125, .7154 and .0721 in 1/65536. The channels are premultiplied, so this is the luminance
    // times the alpha.
    const uint32_t value = alpha ? a : ((13926U * r) + (46885U * g) + (4725U * b) + 32768) >> 16;
    target.pixels[i] = Scale(target.pixels[i], value);
  }
}

void UniteSvgCoverage(SvgCoverage& sum, const SvgCoverage& shape) {
  const SvgPixelRect& area = shape.area;
  if (area.empty()) {
    return;
  }
  const uint8_t* in = shape.values.data();
  for (int y = area.top; y < area.bottom; ++y) {
    uint8_t* out = sum.values.data() +
                   (static_cast<size_t>(y - sum.area.top) * static_cast<size_t>(sum.area.width())) +
                   static_cast<size_t>(area.left - sum.area.left);
    for (int x = 0; x < area.width(); ++x, ++in) {
      out[x] = static_cast<uint8_t>(out[x] + *in - Div255(uint32_t{out[x]} * *in));
    }
  }
}

void IntersectSvgCoverage(SvgCoverage& coverage, const SvgCoverage& by) {
  for (size_t i = 0; i < coverage.values.size(); ++i) {
    coverage.values[i] = static_cast<uint8_t>(Div255(uint32_t{coverage.values[i]} * by.values[i]));
  }
}

}  // namespace mimikit
