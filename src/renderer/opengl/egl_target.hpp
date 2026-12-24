#ifndef MIMIKIT_RENDERER_OPENGL_EGL_TARGET_HPP_
#define MIMIKIT_RENDERER_OPENGL_EGL_TARGET_HPP_

#include <expected>
#include <functional>
#include <memory>

#include <EGL/egl.h>
#include <wayland-egl.h>

#include "mimikit/error.hpp"
#include "renderer/opengl/context.hpp"
#include "renderer/opengl/frame_painter.hpp"
#include "renderer/renderer.hpp"
#include "scene/frame.hpp"

namespace mimikit {

// Draws to a Wayland surface through EGL.
class EglTarget final : public RenderTarget {
 public:
  // `context` and `painter` must outlive the target.
  static std::expected<std::unique_ptr<EglTarget>, Error> Create(OpenGlContext& context,
                                                                 FramePainter& painter,
                                                                 const NativeSurface& surface);
  ~EglTarget() override;

  std::expected<void, Error> Draw(const Frame& frame,
                                  std::move_only_function<void()> before_present) override;

 private:
  struct WindowDeleter {
    void operator()(wl_egl_window* window) const { wl_egl_window_destroy(window); }
  };

  EglTarget(OpenGlContext& context, FramePainter& painter, wl_surface* native)
      : context_(context), painter_(painter), native_(native) {}

  void DestroySurface();
  // Gives the buffers of the next frame this size, and makes them current.
  std::expected<void, Error> Prepare(PixelSize size);

  OpenGlContext& context_;
  FramePainter& painter_;
  wl_surface* native_;
  PixelSize size_{};
  // Both are made for the first frame, which knows the size. Destroyed after `surface_`.
  std::unique_ptr<wl_egl_window, WindowDeleter> window_;
  EGLSurface surface_ = EGL_NO_SURFACE;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_OPENGL_EGL_TARGET_HPP_
