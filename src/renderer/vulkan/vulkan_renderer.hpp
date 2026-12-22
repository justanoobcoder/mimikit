#ifndef MIMIKIT_RENDERER_VULKAN_VULKAN_RENDERER_HPP_
#define MIMIKIT_RENDERER_VULKAN_VULKAN_RENDERER_HPP_

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <string_view>

#include "mimikit/error.hpp"
#include "renderer/renderer.hpp"

namespace mimikit {

struct VulkanRendererOptions {
  bool validation = false;  // Creation fails if the validation layer is not installed.
  // Receives the validation layer's warnings and errors, possibly during a Vulkan call on any
  // thread. The view is only valid during the call.
  std::function<void(std::string_view)> on_validation_message;
};

// Creates a renderer on the best Vulkan 1.3 device: integrated GPUs before discrete ones, CPU
// implementations last. Its targets take a `wl_display` and `wl_surface`.
std::expected<std::unique_ptr<Renderer>, Error> CreateVulkanRenderer(
  const VulkanRendererOptions& options);

// The state of a renderer's glyph atlas, for tests and measurements.
struct AtlasStats {
  uint32_t coverage_side = 0;  // Of the square image; 0 while there is none.
  uint32_t color_side = 0;
  uint64_t uploads = 0;       // Glyphs and masks copied to the GPU so far.
  uint64_t replacements = 0;  // Images that were full and replaced.
  uint64_t failures = 0;      // Glyphs that could not be rasterized.
  uint64_t dropped = 0;       // Glyphs left out because one frame needs more than the atlas holds.
};

// `renderer` must be one made by `CreateVulkanRenderer`.
AtlasStats GetAtlasStats(const Renderer& renderer);

// The state of a renderer's textures of pictures, for tests and measurements.
struct TextureStats {
  uint32_t textures = 0;  // Kept now.
  uint64_t uploads = 0;   // Textures copied to the GPU so far.
  // Pictures left out, counted each time: too large for the device, or out of memory.
  uint64_t failures = 0;
};

// `renderer` must be one made by `CreateVulkanRenderer`.
TextureStats GetTextureStats(const Renderer& renderer);

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_VULKAN_RENDERER_HPP_
