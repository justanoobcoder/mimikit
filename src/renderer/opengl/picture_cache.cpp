#include "renderer/opengl/picture_cache.hpp"

#include <utility>

#include "renderer/image_size.hpp"

namespace mimikit {

std::expected<UniqueTexture, Error> CreateTexture(PixelSize size, bool color, GLint filter) {
  auto texture = MakeGl<UniqueTexture>(glGenTextures);
  glBindTexture(GL_TEXTURE_2D, texture.get());
  glTexStorage2D(GL_TEXTURE_2D, 1, color ? GL_RGBA8 : GL_R8, static_cast<GLsizei>(size.width),
                 static_cast<GLsizei>(size.height));
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  if (!color) {
    for (const GLenum channel :
         {GL_TEXTURE_SWIZZLE_G, GL_TEXTURE_SWIZZLE_B, GL_TEXTURE_SWIZZLE_A}) {
      glTexParameteri(GL_TEXTURE_2D, channel, GL_RED);
    }
  }
  if (auto made = CheckGl("creating a texture"); !made) {
    return std::unexpected(made.error());
  }
  return texture;
}

void WriteTexture(const PixelArea& area, bool color, std::span<const std::byte> pixels) {
  glTexSubImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(area.x), static_cast<GLint>(area.y),
                  static_cast<GLsizei>(area.width), static_cast<GLsizei>(area.height),
                  color ? GL_RGBA : GL_RED, GL_UNSIGNED_BYTE, pixels.data());
}

void PictureCache::Collect() {
  if (std::erase_if(entries_, [](const auto& item) { return item.second.bitmap.expired(); }) > 0) {
    destroyed_ = true;
  }
}

void PictureCache::ReleaseUnused() {
  Collect();
  if (std::exchange(destroyed_, false)) {
    glFinish();
  }
}

bool PictureCache::Find(const std::shared_ptr<const Bitmap>& bitmap) {
  if (entries_.contains(bitmap->id())) {
    return true;
  }
  if (bitmap->size().width == 0 || bitmap->size().height == 0) {
    return false;
  }
  auto texture = Create(*bitmap);
  if (!texture) {
    ++stats_.failures;
    context_->warnings().Add({"a picture is left out: " + texture.error().message});
    return false;
  }
  ++stats_.uploads;
  entries_.emplace(bitmap->id(), Entry{.bitmap = bitmap, .texture = std::move(*texture)});
  return true;
}

std::expected<UniqueTexture, Error> PictureCache::Create(const Bitmap& bitmap) const {
  const PixelSize size = bitmap.size();
  if (auto fits = CheckImageSize(size, context_->max_image_size()); !fits) {
    return std::unexpected(std::move(fits).error());
  }
  const bool color = bitmap.format() == BitmapFormat::kRgba;
  auto texture = CreateTexture(size, color, GL_LINEAR);
  if (!texture) {
    return texture;
  }
  WriteTexture({.width = size.width, .height = size.height}, color, std::as_bytes(bitmap.pixels()));
  if (auto written = CheckGl("copying a picture"); !written) {
    return std::unexpected(std::move(written).error());
  }
  return texture;
}

TextureStats PictureCache::stats() const {
  TextureStats stats = stats_;
  stats.textures = static_cast<uint32_t>(entries_.size());
  return stats;
}

}  // namespace mimikit
