#ifndef MIMIKIT_APP_RENDERER_CHOICE_HPP_
#define MIMIKIT_APP_RENDERER_CHOICE_HPP_

#include <expected>
#include <functional>
#include <memory>
#include <vector>

#include "mimikit/app.hpp"
#include "mimikit/error.hpp"
#include "renderer/renderer.hpp"

namespace mimikit {

// Makes a renderer of each kind. Without `allow_software` it fails if the CPU would do the drawing.
struct RendererFactories {
  using Create =
    std::function<std::expected<std::unique_ptr<Renderer>, Error>(bool allow_software)>;

  Create vulkan{};
  Create opengl{};
};

// Returns the kind that `name` stands for, the value of `MIMIKIT_RENDERER`, or `otherwise` if it is
// null or empty. So does an unknown name, with a warning.
RendererKind ParseRendererKind(const char* name, RendererKind otherwise,
                               std::vector<Error>& warnings);

// Creates the renderer of this kind, or the other one, with a warning, if it does not start.
// `RendererKind::kAuto` prefers a GPU to the CPU, and then OpenGL to Vulkan. Fails with the reasons
// of both if there is none.
std::expected<std::unique_ptr<Renderer>, Error> ChooseRenderer(RendererKind kind,
                                                               const RendererFactories& factories,
                                                               std::vector<Error>& warnings);

}  // namespace mimikit

#endif  // MIMIKIT_APP_RENDERER_CHOICE_HPP_
