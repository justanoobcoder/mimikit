#ifndef MIMIKIT_RENDERER_VULKAN_PIPELINE_HPP_
#define MIMIKIT_RENDERER_VULKAN_PIPELINE_HPP_

#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <vector>

#include <vulkan/vulkan.h>

#include "mimikit/error.hpp"
#include "renderer/draw_list.hpp"
#include "renderer/vulkan/handle.hpp"

namespace mimikit {

// What differs between the pipelines that draw instanced quads.
struct QuadShaders {
  std::span<const uint32_t> vertex{};
  std::span<const uint32_t> fragment{};
  uint32_t stride = 0;  // Bytes per instance.
  std::span<const VkVertexInputAttributeDescription> attributes{};
  VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;  // Null if the shaders read no image.
};

// Draws quads, one per instance, into color attachments of one format, blending premultiplied
// colors. The shaders get the attachment's size and the round clip as push constants.
class QuadPipeline {
 public:
  static std::expected<std::unique_ptr<QuadPipeline>, Error> Create(VkDevice device,
                                                                    VkFormat format,
                                                                    const QuadShaders& shaders);

  // Records one instanced draw inside a rendering scope that covers `extent`, limited to
  // `clip`. `set` is needed if the pipeline has a set layout.
  void Draw(VkCommandBuffer commands, VkBuffer instances, uint32_t first, uint32_t count,
            VkExtent2D extent, const BatchClip& clip, VkDescriptorSet set) const;

 private:
  UniquePipelineLayout layout_;
  UniquePipeline pipeline_;
};

// The pipelines of each format drawn so far, made when first needed. The results live as long as
// this object.
class Pipelines {
 public:
  explicit Pipelines(VkDevice device) : device_(device) {}

  // Draws `RectInstance`s.
  std::expected<const QuadPipeline*, Error> Rect(VkFormat format);
  // Draws `StrokeInstance`s.
  std::expected<const QuadPipeline*, Error> Stroke(VkFormat format);
  // Draws `GlyphInstance`s with the image in a set of `set_layout`.
  std::expected<const QuadPipeline*, Error> Glyph(VkFormat format,
                                                  VkDescriptorSetLayout set_layout);
  // Draws `PictureInstance`s with the texture in a set of `set_layout`.
  std::expected<const QuadPipeline*, Error> Picture(VkFormat format,
                                                    VkDescriptorSetLayout set_layout);

 private:
  struct PerFormat {
    VkFormat format = VK_FORMAT_UNDEFINED;
    std::unique_ptr<QuadPipeline> rect{};
    std::unique_ptr<QuadPipeline> stroke{};
    std::unique_ptr<QuadPipeline> glyph{};
    std::unique_ptr<QuadPipeline> picture{};
  };

  PerFormat& Of(VkFormat format);
  std::expected<const QuadPipeline*, Error> GetOrCreate(std::unique_ptr<QuadPipeline>& pipeline,
                                                        VkFormat format,
                                                        const QuadShaders& shaders);

  VkDevice device_;
  std::vector<PerFormat> formats_;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_PIPELINE_HPP_
