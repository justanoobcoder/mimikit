#ifndef MIMIKIT_RENDERER_OPENGL_PICTURE_CACHE_HPP_
#define MIMIKIT_RENDERER_OPENGL_PICTURE_CACHE_HPP_

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <unordered_map>

#include <GLES3/gl3.h>

#include "mimikit/error.hpp"
#include "renderer/draw_list.hpp"
#include "renderer/opengl/context.hpp"
#include "renderer/opengl/handle.hpp"
#include "renderer/renderer.hpp"
#include "scene/bitmap.hpp"

namespace mimikit {

// Makes a texture of four bytes a texel if `color`, else of one byte of coverage, which reads as
// (c, c, c, c). It is bound afterwards, and has no content yet. `filter` is as for
// `GL_TEXTURE_MIN_FILTER`.
std::expected<UniqueTexture, Error> CreateTexture(PixelSize size, bool color, GLint filter);

// Copies rows without padding into `area` of the bound texture.
void WriteTexture(const PixelArea& area, bool color, std::span<const std::byte> pixels);

// One texture for each bitmap that is drawn on its own, shared by all targets of a renderer and
// kept while somebody else holds the bitmap. Belongs to the render thread.
class PictureCache final : public PictureTextures {
 public:
  // `context` must outlive the cache.
  explicit PictureCache(OpenGlContext& context) : context_(&context) {}

  // Destroys the textures of the bitmaps that are gone. Not between `Find` and drawing what was
  // found.
  void Collect();

  // Collects, and after textures were destroyed, by this or by a frame, waits for the GPU. Without
  // that, a driver can keep their memory for as long as nothing else is drawn.
  void ReleaseUnused();

  bool Find(const std::shared_ptr<const Bitmap>& bitmap) override;

  // Returns the texture of a bitmap that was found, by its id.
  GLuint texture(uint64_t bitmap) const { return entries_.find(bitmap)->second.texture.get(); }

  TextureStats stats() const;

 private:
  struct Entry {
    std::weak_ptr<const Bitmap> bitmap{};
    UniqueTexture texture{};
  };

  std::expected<UniqueTexture, Error> Create(const Bitmap& bitmap) const;

  OpenGlContext* context_;
  std::unordered_map<uint64_t, Entry> entries_;  // By the bitmap's id.
  bool destroyed_ = false;                       // Textures, since the last release.
  TextureStats stats_;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_OPENGL_PICTURE_CACHE_HPP_
