#ifndef MIMIKIT_RENDERER_RENDERER_HPP_
#define MIMIKIT_RENDERER_RENDERER_HPP_

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <vector>

#include "mimikit/error.hpp"
#include "scene/frame.hpp"

namespace mimikit {

// A window as the platform's graphics API sees it. For Wayland: a `wl_display*` and `wl_surface*`.
struct NativeSurface {
  void* display = nullptr;
  void* surface = nullptr;
};

// Pixels read back from the GPU: 8-bit RGBA with premultiplied alpha, rows without padding.
struct Snapshot {
  PixelSize size{};
  std::vector<uint8_t> rgba{};
};

// The state of a renderer's glyph atlas, for tests and measurements.
struct AtlasStats {
  uint32_t coverage_side = 0;  // Of the square image; 0 while there is none.
  uint32_t color_side = 0;
  uint64_t uploads = 0;       // Glyphs and masks copied to the GPU so far.
  uint64_t replacements = 0;  // Images that were full and replaced.
  uint64_t failures = 0;      // Glyphs that could not be rasterized.
  uint64_t dropped = 0;       // Glyphs left out because one frame needs more than the atlas holds.
};

// The state of a renderer's textures of pictures, for tests and measurements.
struct TextureStats {
  uint32_t textures = 0;  // Kept now.
  uint64_t uploads = 0;   // Textures copied to the GPU so far.
  // Pictures left out, counted each time: too large for the device, or out of memory.
  uint64_t failures = 0;
};

// The drawing surface of one window. Belongs to the render thread, like its renderer.
class RenderTarget {
 public:
  RenderTarget() = default;
  RenderTarget(const RenderTarget&) = delete;
  RenderTarget& operator=(const RenderTarget&) = delete;
  virtual ~RenderTarget() = default;

  // Draws `frame` and presents it, adapting to `frame.pixel_size`. Calls `before_present` exactly
  // once on success, right before the present, because presenting commits the window's surface.
  // On failure it may not have been called and nothing was shown.
  virtual std::expected<void, Error> Draw(const Frame& frame,
                                          std::move_only_function<void()> before_present) = 0;
};

// Draws frames with one graphics API. Not thread-safe: the render thread owns it. Targets must be
// destroyed before their renderer.
class Renderer {
 public:
  Renderer() = default;
  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;
  virtual ~Renderer() = default;

  // The native surface must outlive the returned target.
  virtual std::expected<std::unique_ptr<RenderTarget>, Error> CreateTarget(
    const NativeSurface& surface) = 0;

  // Draws `frame` without a window and waits for the result. For tests; slow.
  virtual std::expected<Snapshot, Error> DrawToImage(const Frame& frame) = 0;

  // Returns what was left out of the frames drawn since the last call, such as the glyphs of a
  // broken font. The same message comes only once in the life of the renderer.
  virtual std::vector<Error> TakeWarnings() = 0;

  // Frees what is only kept for work that is over: copies of pictures on their way to the GPU, and
  // the textures of bitmaps that are gone. Waits for the GPU if much can be freed by that. The
  // render thread calls it each time it has nothing left to do.
  virtual void ReleaseUnused() = 0;

  virtual AtlasStats atlas_stats() const = 0;
  virtual TextureStats texture_stats() const = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_RENDERER_HPP_
