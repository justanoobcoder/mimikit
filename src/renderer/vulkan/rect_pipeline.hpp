#ifndef MIMIKIT_RENDERER_VULKAN_RECT_PIPELINE_HPP_
#define MIMIKIT_RENDERER_VULKAN_RECT_PIPELINE_HPP_

#include <array>
#include <expected>
#include <memory>
#include <utility>
#include <vector>

#include <vulkan/vulkan.h>

#include "mimikit/error.hpp"
#include "renderer/vulkan/handle.hpp"
#include "scene/frame.hpp"

namespace mimikit {

// One rectangle as the shaders read it: physical pixels, premultiplied colors.
struct RectInstance {
  std::array<float, 4> rect;  // x, y, width, height
  std::array<float, 4> fill;
  std::array<float, 4> border_color;
  std::array<float, 2> shape;  // radius, border width
};

// Returns `color` with its channels multiplied by its alpha.
std::array<float, 4> Premultiply(const Color& color);

// Converts the frame's rectangles, keeping their order and dropping those that cover nothing inside
// the frame.
std::vector<RectInstance> BuildInstances(const Frame& frame);

// Draws rectangles into color attachments of one format, one instance each.
class RectPipeline {
 public:
  static std::expected<std::unique_ptr<RectPipeline>, Error> Create(VkDevice device,
                                                                    VkFormat format);

  // Records one instanced draw inside a rendering scope that covers `extent`.
  void Draw(VkCommandBuffer commands, VkBuffer instances, uint32_t count, VkExtent2D extent) const;

 private:
  UniquePipelineLayout layout_;
  UniquePipeline pipeline_;
};

// The rectangle pipeline of each format drawn so far.
class RectPipelines {
 public:
  explicit RectPipelines(VkDevice device) : device_(device) {}

  // The result lives as long as this object.
  std::expected<const RectPipeline*, Error> Get(VkFormat format);

 private:
  VkDevice device_;
  std::vector<std::pair<VkFormat, std::unique_ptr<RectPipeline>>> pipelines_;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_RECT_PIPELINE_HPP_
