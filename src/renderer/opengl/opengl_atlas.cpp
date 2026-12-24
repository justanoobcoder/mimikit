#include "renderer/opengl/opengl_atlas.hpp"

#include <utility>

#include "renderer/opengl/picture_cache.hpp"

namespace mimikit {

std::expected<void, Error> OpenGlAtlas::ReplaceImage(bool color, uint32_t side) {
  auto texture = CreateTexture({side, side}, color, GL_NEAREST);
  if (!texture) {
    return std::unexpected(texture.error());
  }
  textures_[color ? 1 : 0] = std::move(*texture);
  return {};
}

void OpenGlAtlas::Upload() {
  for (const bool color : {false, true}) {
    if (copies(color).empty()) {
      continue;
    }
    glBindTexture(GL_TEXTURE_2D, texture(color));
    for (const Copy& copy : copies(color)) {
      WriteTexture({.x = copy.x, .y = copy.y, .width = copy.width, .height = copy.height}, color,
                   pending().subspan(copy.offset));
    }
  }
  ClearCopies();
}

}  // namespace mimikit
