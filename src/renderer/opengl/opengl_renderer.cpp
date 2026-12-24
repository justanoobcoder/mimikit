#include "renderer/opengl/opengl_renderer.hpp"

#include <cstddef>
#include <utility>
#include <vector>

#include <GLES3/gl3.h>

#include "renderer/image_size.hpp"
#include "renderer/opengl/context.hpp"
#include "renderer/opengl/egl_target.hpp"
#include "renderer/opengl/frame_painter.hpp"
#include "renderer/opengl/handle.hpp"

namespace mimikit {
namespace {

class OpenGlRenderer final : public Renderer {
 public:
  explicit OpenGlRenderer(std::unique_ptr<OpenGlContext> context)
      : context_(std::move(context)), painter_(*context_) {}

  std::expected<std::unique_ptr<RenderTarget>, Error> CreateTarget(
    const NativeSurface& surface) override {
    return EglTarget::Create(*context_, painter_, surface);
  }

  std::expected<Snapshot, Error> DrawToImage(const Frame& frame) override {
    const PixelSize size = frame.pixel_size;
    if (auto checked = CheckImageSize(size, context_->max_image_size()); !checked) {
      return std::unexpected(checked.error());
    }
    const auto width = static_cast<GLsizei>(size.width);
    const auto height = static_cast<GLsizei>(size.height);
    const auto image = MakeGl<UniqueRenderbuffer>(glGenRenderbuffers);
    glBindRenderbuffer(GL_RENDERBUFFER, image.get());
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
    // Deleting it binds the default framebuffer again, which windows draw to.
    const auto framebuffer = MakeGl<UniqueFramebuffer>(glGenFramebuffers);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer.get());
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, image.get());
    if (auto created = CheckGl("creating an image"); !created) {
      return std::unexpected(created.error());
    }
    if (auto painted = painter_.Paint(frame, false); !painted) {
      return std::unexpected(painted.error());
    }
    Snapshot snapshot{.size = size};
    snapshot.rgba.resize(std::size_t{size.width} * size.height * 4);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, snapshot.rgba.data());
    if (auto read = CheckGl("reading an image"); !read) {
      return std::unexpected(read.error());
    }
    return snapshot;
  }

  std::vector<Error> TakeWarnings() override { return context_->warnings().Take(); }
  // The context stays current without a window too.
  void ReleaseUnused() override { painter_.ReleaseUnused(); }

  AtlasStats atlas_stats() const override { return painter_.atlas().stats(); }
  TextureStats texture_stats() const override { return painter_.pictures().stats(); }

 private:
  std::unique_ptr<OpenGlContext> context_;
  FramePainter painter_;
};

}  // namespace

std::expected<std::unique_ptr<Renderer>, Error> CreateOpenGlRenderer(
  OpenGlRendererOptions options) {
  auto context = OpenGlContext::Create(std::move(options));
  if (!context) {
    return std::unexpected(context.error());
  }
  return std::make_unique<OpenGlRenderer>(std::move(*context));
}

}  // namespace mimikit
