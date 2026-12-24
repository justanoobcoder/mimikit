#ifndef MIMIKIT_RENDERER_VULKAN_VULKAN_RENDERER_HPP_
#define MIMIKIT_RENDERER_VULKAN_VULKAN_RENDERER_HPP_

#include <expected>
#include <functional>
#include <memory>
#include <string_view>

#include "mimikit/error.hpp"
#include "renderer/renderer.hpp"

namespace mimikit {

struct VulkanRendererOptions {
  // The `wl_display` that the renderer must be able to present to. Null not to ask for that.
  void* display = nullptr;
  bool allow_software = true;  // Without it, creation fails if the CPU would do the drawing.
  bool validation = false;     // Creation fails if the validation layer is not installed.
  // Receives the validation layer's warnings and errors, possibly during a Vulkan call on any
  // thread. The view is only valid during the call.
  std::function<void(std::string_view)> on_validation_message{};
};

// Creates a renderer on the best Vulkan 1.3 device: integrated GPUs before discrete ones, CPU
// implementations last. Its targets take a `wl_display` and `wl_surface`.
std::expected<std::unique_ptr<Renderer>, Error> CreateVulkanRenderer(
  const VulkanRendererOptions& options);

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_VULKAN_RENDERER_HPP_
