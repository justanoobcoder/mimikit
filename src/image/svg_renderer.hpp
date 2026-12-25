#ifndef MIMIKIT_IMAGE_SVG_RENDERER_HPP_
#define MIMIKIT_IMAGE_SVG_RENDERER_HPP_

// Draws a parsed SVG. Free functions without global state, callable from any thread. The document
// is untrusted: time and memory are limited, and what is past a limit is an Error.

#include <cstddef>
#include <cstdint>
#include <expected>
#include <vector>

#include "core/pixel_size.hpp"
#include "image/svg_document.hpp"
#include "mimikit/error.hpp"

namespace mimikit {

// How deep elements may be inside one another, counted through <use>, clip paths, masks and
// markers. Each level is a few calls on the stack, and the document itself may be this deep.
inline constexpr int kMaxSvgNesting = static_cast<int>(kMaxSvgFileDepth);
// How many elements may be looked at, those counted again that are drawn again by a <use>, a clip
// path, a mask or a marker. As many as a file may hold.
inline constexpr size_t kMaxSvgVisits = kMaxSvgFileElements;
// How many points the lines of one flattened path may have; one with more is not drawn. As for the
// outline of a stroke, 64 MiB of points.
inline constexpr size_t kMaxSvgFlatPoints = size_t{1} << 22;
// The work that one drawing may take, roughly in nanoseconds of a current processor: a pixel
// filled or composited is 1, and see the weights in the source. A picture gets kSvgWorkPerPixel
// more for each of its pixels, so that the largest may still be filled over 24 times with a color
// or 14 times with a gradient. The worst found, long paths of arcs, took 7 s for a small picture
// and 19 s for one of 8192 x 8192 on a desktop processor of 2026.
inline constexpr uint64_t kMaxSvgWork = uint64_t{1} << 31;
inline constexpr uint64_t kSvgWorkPerPixel = 48;
// The layers, masks and clip paths that are held at one time may take 8 times the bytes of the
// picture, as each level of nesting needs one, but at least what 8 layers of 1024 x 1024 take, and
// never more than 512 MiB.
inline constexpr uint64_t kMinSvgLayerBytes = uint64_t{32} << 20;
inline constexpr uint64_t kMaxSvgLayerBytes = uint64_t{512} << 20;

struct SvgSize {
  double width = 0;
  double height = 0;
};

// Returns the size in pixels that a document asks for: its `width` and `height`, else what its
// `viewBox` or its shapes say. Both are positive; a document without them is an Error.
std::expected<SvgSize, Error> MeasureSvg(const SvgDocument& document);

// Returns the document stretched to `size`, as rows of premultiplied RGBA without padding. A size
// of more than kMaxImagePixels or with a side of more than kMaxImageSide is an Error. `max_work`,
// to which the work for the pixels is added, is lower than kMaxSvgWork in tests, which run without
// optimization.
std::expected<std::vector<uint8_t>, Error> DrawSvg(const SvgDocument& document, PixelSize size,
                                                   uint64_t max_work = kMaxSvgWork);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_SVG_RENDERER_HPP_
