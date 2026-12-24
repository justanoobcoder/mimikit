#ifndef MIMIKIT_RENDERER_OPENGL_OPENGL_ATLAS_HPP_
#define MIMIKIT_RENDERER_OPENGL_OPENGL_ATLAS_HPP_

#include <array>
#include <cstdint>
#include <expected>

#include <GLES3/gl3.h>

#include "mimikit/error.hpp"
#include "renderer/glyph_atlas.hpp"
#include "renderer/opengl/context.hpp"
#include "renderer/opengl/handle.hpp"

namespace mimikit {

// The textures of a glyph atlas, and the copies into them.
class OpenGlAtlas final : public GlyphAtlas {
 public:
  // `context` must outlive the atlas.
  explicit OpenGlAtlas(OpenGlContext& context)
      : GlyphAtlas(context.max_image_size(), context.warnings()) {}

  // Copies the glyphs that are not in the textures yet.
  void Upload();

  // Valid once a glyph was found, for the kind of image that glyph is in.
  GLuint texture(bool color) const { return textures_[color ? 1 : 0].get(); }

 private:
  std::expected<void, Error> ReplaceImage(bool color, uint32_t side) override;

  std::array<UniqueTexture, 2> textures_;  // Coverage, color.
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_OPENGL_OPENGL_ATLAS_HPP_
