#ifndef MIMIKIT_RENDERER_OPENGL_CONTEXT_HPP_
#define MIMIKIT_RENDERER_OPENGL_CONTEXT_HPP_

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <string_view>
#include <utility>

#include <EGL/egl.h>
#include <GLES3/gl3.h>
// After the header above, which it extends.
#include <GLES2/gl2ext.h>

#include "mimikit/error.hpp"
#include "renderer/opengl/opengl_renderer.hpp"
#include "renderer/warnings.hpp"

namespace mimikit {

// Fails with the last error of EGL, after the call of `function` failed.
std::unexpected<Error> FailEgl(std::string_view function);

// Fails if an OpenGL call since the last check did, and forgets these errors. `what` says what they
// were for.
std::expected<void, Error> CheckGl(std::string_view what);

// The connection to EGL with its one OpenGL ES context, which is current for as long as this lives,
// so that OpenGL objects can be made and destroyed at any time. Belongs to the render thread.
class OpenGlContext {
 public:
  static std::expected<std::unique_ptr<OpenGlContext>, Error> Create(OpenGlRendererOptions options);
  OpenGlContext(const OpenGlContext&) = delete;
  OpenGlContext& operator=(const OpenGlContext&) = delete;
  ~OpenGlContext();

  EGLDisplay display() const { return display_; }
  EGLConfig config() const { return config_; }
  // The `wl_display` it was made for, or null.
  void* native_display() const { return options_.display; }
  // The longest side of a texture, and of what can be drawn to.
  uint32_t max_image_size() const { return max_image_size_; }
  Warnings& warnings() { return warnings_; }

  // Has the default framebuffer be that of `surface`, or none for `EGL_NO_SURFACE`.
  std::expected<void, Error> MakeCurrent(EGLSurface surface);

  // Fails if the GPU was reset, after which nothing is drawn any more.
  std::expected<void, Error> CheckReset() const;

 private:
  explicit OpenGlContext(OpenGlRendererOptions options) : options_(std::move(options)) {}

  std::expected<void, Error> Connect();
  std::expected<void, Error> ChooseConfig();
  std::expected<void, Error> CreateContext();
  // Has the driver report errors to the options' callback, which must not move any more.
  std::expected<void, Error> WatchErrors();

  OpenGlRendererOptions options_;
  EGLDisplay display_ = EGL_NO_DISPLAY;
  EGLConfig config_ = nullptr;
  EGLContext context_ = EGL_NO_CONTEXT;
  EGLSurface current_ = EGL_NO_SURFACE;
  uint32_t max_image_size_ = 0;
  PFNGLGETGRAPHICSRESETSTATUSEXTPROC reset_status_ = nullptr;  // Null if resets are not told.
  Warnings warnings_;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_OPENGL_CONTEXT_HPP_
