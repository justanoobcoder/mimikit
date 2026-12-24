#ifndef MIMIKIT_RENDERER_OPENGL_OPENGL_RENDERER_HPP_
#define MIMIKIT_RENDERER_OPENGL_OPENGL_RENDERER_HPP_

#include <expected>
#include <functional>
#include <memory>
#include <string_view>

#include "mimikit/error.hpp"
#include "renderer/renderer.hpp"

namespace mimikit {

struct OpenGlRendererOptions {
  // The `wl_display` of the surfaces that targets are made for, which must outlive the renderer.
  // Null for a renderer that only draws to images.
  void* display = nullptr;
  bool allow_software = true;  // Without it, creation fails if the CPU would do the drawing.
  bool validation = false;     // Creation fails if the driver has no debug output.
  // Receives the errors that the driver finds, possibly during an OpenGL call. The view is only
  // valid during the call.
  std::function<void(std::string_view)> on_validation_message{};
};

// Creates a renderer on OpenGL ES 3.0, on the device that EGL chooses. The renderer must be used
// and destroyed on the thread that made it, and only one may exist for a display at a time.
std::expected<std::unique_ptr<Renderer>, Error> CreateOpenGlRenderer(OpenGlRendererOptions options);

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_OPENGL_OPENGL_RENDERER_HPP_
