#include "app/renderer_choice.hpp"

#include <string>
#include <string_view>
#include <utility>

namespace mimikit {

RendererKind ParseRendererKind(const char* name, RendererKind otherwise,
                               std::vector<Error>& warnings) {
  const std::string_view text = name != nullptr ? name : "";
  if (text.empty()) {
    return otherwise;
  }
  if (text == "vulkan") {
    return RendererKind::kVulkan;
  }
  if (text == "opengl") {
    return RendererKind::kOpenGl;
  }
  warnings.push_back(
    {"MIMIKIT_RENDERER is '" + std::string(text) + "', but must be vulkan or opengl"});
  return otherwise;
}

std::expected<std::unique_ptr<Renderer>, Error> ChooseRenderer(RendererKind kind,
                                                               const RendererFactories& factories,
                                                               std::vector<Error>& warnings) {
  if (kind == RendererKind::kAuto) {
    // An old machine may well have Vulkan on the CPU but OpenGL on its GPU.
    for (const RendererFactories::Create* create : {&factories.vulkan, &factories.opengl}) {
      if (auto renderer = (*create)(false); renderer) {
        return renderer;
      }
    }
  }
  const bool opengl_first = kind == RendererKind::kOpenGl;
  auto first = (opengl_first ? factories.opengl : factories.vulkan)(true);
  if (first) {
    return first;
  }
  auto second = (opengl_first ? factories.vulkan : factories.opengl)(true);
  const std::string first_name = opengl_first ? "OpenGL" : "Vulkan";
  const std::string second_name = opengl_first ? "Vulkan" : "OpenGL";
  if (!second) {
    return std::unexpected(Error{"no renderer starts: " + first_name + ": " +
                                 first.error().message + "; " + second_name + ": " +
                                 second.error().message});
  }
  if (kind != RendererKind::kAuto) {
    warnings.push_back(
      {first_name + " does not start, so " + second_name + " is used: " + first.error().message});
  }
  return second;
}

}  // namespace mimikit
