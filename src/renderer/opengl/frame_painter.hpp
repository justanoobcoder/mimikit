#ifndef MIMIKIT_RENDERER_OPENGL_FRAME_PAINTER_HPP_
#define MIMIKIT_RENDERER_OPENGL_FRAME_PAINTER_HPP_

#include <array>
#include <expected>
#include <optional>
#include <vector>

#include "core/pixel_size.hpp"
#include "mimikit/error.hpp"
#include "renderer/draw_list.hpp"
#include "renderer/opengl/context.hpp"
#include "renderer/opengl/handle.hpp"
#include "renderer/opengl/opengl_atlas.hpp"
#include "renderer/opengl/picture_cache.hpp"
#include "renderer/opengl/quad_program.hpp"
#include "scene/frame.hpp"

namespace mimikit {

// Draws frames into the current framebuffer, with the glyphs, textures and shaders that all targets
// of a renderer share. Belongs to the render thread.
class FramePainter {
 public:
  // `context` must outlive the painter.
  explicit FramePainter(OpenGlContext& context) : atlas_(context), pictures_(context) {}

  // Draws the whole frame. The framebuffer must have its size, and is that of a window or an image
  // that is read back, whose first row is the top one.
  std::expected<void, Error> Paint(const Frame& frame, bool window);

  // Destroys the textures of the bitmaps that are gone.
  void ReleaseUnused() { pictures_.ReleaseUnused(); }

  const OpenGlAtlas& atlas() const { return atlas_; }
  const PictureCache& pictures() const { return pictures_; }

 private:
  // The program for a kind of batch, both kinds of glyphs having the same. Made when it is first
  // needed, so that an app without text or strokes pays nothing for them.
  std::expected<const QuadProgram*, Error> Program(DrawBatchKind kind);
  // Makes the programs that the list needs and gives them their instances.
  std::expected<void, Error> UploadInstances();

  // Makes the images that the groups of the list are drawn into, or destroys those that are left
  // from a frame that had some.
  std::expected<void, Error> PrepareLayers(PixelSize size);

  // The framebuffer goes before its image.
  struct Layer {
    UniqueTexture texture{};
    UniqueFramebuffer framebuffer{};
  };

  OpenGlAtlas atlas_;
  PictureCache pictures_;
  std::array<std::optional<QuadProgram>, 4> programs_;
  DrawList list_;
  std::vector<Layer> layers_;
  PixelSize layer_size_{};
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_OPENGL_FRAME_PAINTER_HPP_
