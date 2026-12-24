#include "renderer/opengl/egl_target.hpp"

#include <utility>

#include "renderer/image_size.hpp"

namespace mimikit {

std::expected<std::unique_ptr<EglTarget>, Error> EglTarget::Create(OpenGlContext& context,
                                                                   FramePainter& painter,
                                                                   const NativeSurface& surface) {
  if (surface.display == nullptr || surface.surface == nullptr) {
    return std::unexpected(Error{"the native surface is null"});
  }
  if (surface.display != context.native_display()) {
    return std::unexpected(Error{"the renderer was made for another display"});
  }
  return std::unique_ptr<EglTarget>(
    new EglTarget(context, painter, static_cast<wl_surface*>(surface.surface)));
}

EglTarget::~EglTarget() { DestroySurface(); }

void EglTarget::DestroySurface() {
  if (surface_ == EGL_NO_SURFACE) {
    return;
  }
  // A surface that is current would only be destroyed later, when the native one may be gone.
  static_cast<void>(context_.MakeCurrent(EGL_NO_SURFACE));
  static_cast<void>(eglDestroySurface(context_.display(), std::exchange(surface_, EGL_NO_SURFACE)));
}

std::expected<void, Error> EglTarget::Prepare(PixelSize size) {
  const auto width = static_cast<int>(size.width);
  const auto height = static_cast<int>(size.height);
  if (surface_ != EGL_NO_SURFACE) {
    if (size != size_) {
      wl_egl_window_resize(window_.get(), width, height, 0, 0);
      size_ = size;
    }
    return context_.MakeCurrent(surface_);
  }
  window_.reset(wl_egl_window_create(native_, width, height));
  if (!window_) {
    return std::unexpected(Error{"wl_egl_window_create failed"});
  }
  surface_ =
    eglCreatePlatformWindowSurface(context_.display(), context_.config(), window_.get(), nullptr);
  if (surface_ == EGL_NO_SURFACE) {
    return FailEgl("eglCreatePlatformWindowSurface");
  }
  size_ = size;
  if (auto current = context_.MakeCurrent(surface_); !current) {
    DestroySurface();
    return current;
  }
  // Belongs to the surface. The frame callbacks set the pace, so presenting must not wait for them.
  if (eglSwapInterval(context_.display(), 0) != EGL_TRUE) {
    auto failed = FailEgl("eglSwapInterval");
    DestroySurface();  // Or the next frame would use it with the wrong interval.
    return failed;
  }
  return {};
}

std::expected<void, Error> EglTarget::Draw(const Frame& frame,
                                           std::move_only_function<void()> before_present) {
  if (auto checked = CheckImageSize(frame.pixel_size, context_.max_image_size()); !checked) {
    return checked;
  }
  if (auto prepared = Prepare(frame.pixel_size); !prepared) {
    return prepared;
  }
  const auto painted = painter_.Paint(frame, true);
  // First, as a reset can be why painting failed.
  if (auto running = context_.CheckReset(); !running) {
    return running;
  }
  if (!painted) {
    return painted;
  }
  before_present();
  if (eglSwapBuffers(context_.display(), surface_) != EGL_TRUE) {
    return FailEgl("eglSwapBuffers");
  }
  return {};
}

}  // namespace mimikit
