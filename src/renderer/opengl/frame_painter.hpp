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

  // Destroys the textures of the bitmaps that are gone, and the layers. Then waits for the GPU if
  // any were destroyed, now or by a frame: a driver can keep their memory for as long as nothing
  // else is drawn.
  void ReleaseUnused();

  const OpenGlAtlas& atlas() const { return atlas_; }
  const PictureCache& pictures() const { return pictures_; }

 private:
  // The program for a kind of batch, both kinds of glyphs having the same. Made when it is first
  // needed, so that an app without text or strokes pays nothing for them.
  std::expected<const QuadProgram*, Error> Program(DrawBatchKind kind);
  // Makes the programs that the list needs and gives them their instances.
  std::expected<void, Error> UploadInstances();

  // The framebuffer goes before its image.
  struct Layer {
    UniqueTexture texture{};
    UniqueFramebuffer framebuffer{};
  };
  // The layers for frames of one size. The windows share them.
  struct LayerSet {
    PixelSize size{};
    std::vector<Layer> layers{};
    int unused = 0;  // For how many frames, of any window.
  };

  // Makes the layers that the groups of the list are drawn into, and returns them; null if it has
  // none. Destroys those that were not used for a while.
  std::expected<const std::vector<Layer>*, Error> PrepareLayers(PixelSize size);

  OpenGlAtlas atlas_;
  PictureCache pictures_;
  std::array<std::optional<QuadProgram>, 4> programs_;
  DrawList list_;
  std::vector<LayerSet> layers_;
  bool layers_destroyed_ = false;  // Since the last ReleaseUnused.
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_OPENGL_FRAME_PAINTER_HPP_
