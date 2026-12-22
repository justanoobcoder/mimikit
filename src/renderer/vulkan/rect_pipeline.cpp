#include "renderer/vulkan/rect_pipeline.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <variant>

#include "renderer/vulkan/check.hpp"

namespace mimikit {
namespace {

// SPIR-V compiled from rect.vert and rect.frag by the build.
constexpr uint32_t kVertexShader[] = {
#include "renderer/vulkan/rect.vert.inc"
};
constexpr uint32_t kFragmentShader[] = {
#include "renderer/vulkan/rect.frag.inc"
};

std::expected<UniqueShaderModule, Error> CreateShader(VkDevice device,
                                                      std::span<const uint32_t> code) {
  const VkShaderModuleCreateInfo info{
    .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
    .codeSize = code.size_bytes(),
    .pCode = code.data(),
  };
  return CreateHandle<UniqueShaderModule>(vkCreateShaderModule, device, info,
                                          "vkCreateShaderModule");
}

}  // namespace

std::array<float, 4> Premultiply(const Color& color) {
  return {color.red * color.alpha, color.green * color.alpha, color.blue * color.alpha,
          color.alpha};
}

std::vector<RectInstance> BuildInstances(const Frame& frame) {
  const auto width = static_cast<float>(frame.pixel_size.width);
  const auto height = static_cast<float>(frame.pixel_size.height);
  std::vector<RectInstance> instances;
  instances.reserve(frame.items.size());
  for (const FrameItem& item : frame.items) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    if (rect == nullptr) {
      continue;
    }
    const RoundedRect& source = *rect;
    const float x = source.rect.x * frame.scale;
    const float y = source.rect.y * frame.scale;
    const float w = source.rect.width * frame.scale;
    const float h = source.rect.height * frame.scale;
    if (w <= 0 || h <= 0 || x >= width || y >= height || x + w <= 0 || y + h <= 0) {
      continue;
    }
    const float radius = std::clamp(source.radius * frame.scale, 0.0F, std::min(w, h) / 2);
    instances.push_back({
      .rect = {x, y, w, h},
      .fill = Premultiply(source.fill),
      .border_color = Premultiply(source.border_color),
      .shape = {radius, std::max(source.border_width * frame.scale, 0.0F)},
    });
  }
  return instances;
}

std::expected<std::unique_ptr<RectPipeline>, Error> RectPipeline::Create(VkDevice device,
                                                                         VkFormat format) {
  auto vertex = CreateShader(device, kVertexShader);
  if (!vertex) {
    return std::unexpected(vertex.error());
  }
  auto fragment = CreateShader(device, kFragmentShader);
  if (!fragment) {
    return std::unexpected(fragment.error());
  }

  auto self = std::make_unique<RectPipeline>();
  const VkPushConstantRange viewport_range{
    .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
    .size = 2 * sizeof(float),
  };
  const VkPipelineLayoutCreateInfo layout_info{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
    .pushConstantRangeCount = 1,
    .pPushConstantRanges = &viewport_range,
  };
  auto layout = CreateHandle<UniquePipelineLayout>(vkCreatePipelineLayout, device, layout_info,
                                                   "vkCreatePipelineLayout");
  if (!layout) {
    return std::unexpected(layout.error());
  }
  self->layout_ = std::move(*layout);

  const std::array<VkPipelineShaderStageCreateInfo, 2> stages = {{
    {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .stage = VK_SHADER_STAGE_VERTEX_BIT,
      .module = vertex->get(),
      .pName = "main",
    },
    {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
      .module = fragment->get(),
      .pName = "main",
    },
  }};
  const VkVertexInputBindingDescription binding{
    .binding = 0,
    .stride = sizeof(RectInstance),
    .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE,
  };
  const std::array<VkVertexInputAttributeDescription, 4> attributes = {{
    {0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(RectInstance, rect)},
    {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(RectInstance, fill)},
    {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(RectInstance, border_color)},
    {3, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(RectInstance, shape)},
  }};
  const VkPipelineVertexInputStateCreateInfo vertex_input{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
    .vertexBindingDescriptionCount = 1,
    .pVertexBindingDescriptions = &binding,
    .vertexAttributeDescriptionCount = attributes.size(),
    .pVertexAttributeDescriptions = attributes.data(),
  };
  const VkPipelineInputAssemblyStateCreateInfo assembly{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
    .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
  };
  const VkPipelineViewportStateCreateInfo viewport{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
    .viewportCount = 1,
    .scissorCount = 1,
  };
  const VkPipelineRasterizationStateCreateInfo rasterization{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
    .polygonMode = VK_POLYGON_MODE_FILL,
    .cullMode = VK_CULL_MODE_NONE,
    .lineWidth = 1,
  };
  const VkPipelineMultisampleStateCreateInfo multisample{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
    .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
  };
  // Premultiplied "source over".
  const VkPipelineColorBlendAttachmentState blend_attachment{
    .blendEnable = VK_TRUE,
    .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
    .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
    .colorBlendOp = VK_BLEND_OP_ADD,
    .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
    .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
    .alphaBlendOp = VK_BLEND_OP_ADD,
    .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                      VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
  };
  const VkPipelineColorBlendStateCreateInfo blend{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
    .attachmentCount = 1,
    .pAttachments = &blend_attachment,
  };
  const std::array<VkDynamicState, 2> dynamic_states = {VK_DYNAMIC_STATE_VIEWPORT,
                                                        VK_DYNAMIC_STATE_SCISSOR};
  const VkPipelineDynamicStateCreateInfo dynamic{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
    .dynamicStateCount = dynamic_states.size(),
    .pDynamicStates = dynamic_states.data(),
  };
  const VkPipelineRenderingCreateInfo rendering{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
    .colorAttachmentCount = 1,
    .pColorAttachmentFormats = &format,
  };
  const VkGraphicsPipelineCreateInfo info{
    .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
    .pNext = &rendering,
    .stageCount = stages.size(),
    .pStages = stages.data(),
    .pVertexInputState = &vertex_input,
    .pInputAssemblyState = &assembly,
    .pViewportState = &viewport,
    .pRasterizationState = &rasterization,
    .pMultisampleState = &multisample,
    .pColorBlendState = &blend,
    .pDynamicState = &dynamic,
    .layout = self->layout_.get(),
  };
  VkPipeline pipeline = VK_NULL_HANDLE;
  if (const VkResult result =
        vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
      result != VK_SUCCESS) {
    return Fail("vkCreateGraphicsPipelines", result);
  }
  self->pipeline_ = UniquePipeline(device, pipeline);
  return self;
}

void RectPipeline::Draw(VkCommandBuffer commands, VkBuffer instances, uint32_t count,
                        VkExtent2D extent) const {
  const std::array<float, 2> size = {static_cast<float>(extent.width),
                                     static_cast<float>(extent.height)};
  const VkViewport viewport{.width = size[0], .height = size[1], .maxDepth = 1};
  const VkRect2D scissor{.extent = extent};
  const VkDeviceSize offset = 0;
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.get());
  vkCmdSetViewport(commands, 0, 1, &viewport);
  vkCmdSetScissor(commands, 0, 1, &scissor);
  vkCmdPushConstants(commands, layout_.get(), VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(size),
                     size.data());
  vkCmdBindVertexBuffers(commands, 0, 1, &instances, &offset);
  vkCmdDraw(commands, 4, count, 0, 0);
}

std::expected<const RectPipeline*, Error> RectPipelines::Get(VkFormat format) {
  for (const auto& [existing, pipeline] : pipelines_) {
    if (existing == format) {
      return pipeline.get();
    }
  }
  auto pipeline = RectPipeline::Create(device_, format);
  if (!pipeline) {
    return std::unexpected(pipeline.error());
  }
  return pipelines_.emplace_back(format, std::move(*pipeline)).second.get();
}

}  // namespace mimikit
