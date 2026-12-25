#include "renderer/vulkan/pipeline.hpp"

#include <array>
#include <cstddef>
#include <utility>

#include "renderer/draw_list.hpp"
#include "renderer/vulkan/check.hpp"

namespace mimikit {
namespace {

// SPIR-V compiled from the shaders by the build.
constexpr uint32_t kRectVertexShader[] = {
#include "renderer/vulkan/rect.vert.inc"
};
constexpr uint32_t kRectFragmentShader[] = {
#include "renderer/vulkan/rect.frag.inc"
};
constexpr uint32_t kStrokeVertexShader[] = {
#include "renderer/vulkan/stroke.vert.inc"
};
constexpr uint32_t kStrokeFragmentShader[] = {
#include "renderer/vulkan/stroke.frag.inc"
};
constexpr uint32_t kGlyphVertexShader[] = {
#include "renderer/vulkan/glyph.vert.inc"
};
constexpr uint32_t kGlyphFragmentShader[] = {
#include "renderer/vulkan/glyph.frag.inc"
};
constexpr uint32_t kPictureVertexShader[] = {
#include "renderer/vulkan/picture.vert.inc"
};
constexpr uint32_t kPictureFragmentShader[] = {
#include "renderer/vulkan/picture.frag.inc"
};

// The push constants, as the shaders lay them out.
struct Constants {
  std::array<float, 2> viewport{};
  std::array<float, 2> padding{};  // A vec4 starts at a multiple of 16 bytes.
  std::array<float, 4> clip_rect{};
  std::array<float, 4> clip_radii{};
};
constexpr VkShaderStageFlags kConstantStages =
  VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

constexpr VkFormat FormatOf(uint32_t floats) {
  switch (floats) {
    case 1:
      return VK_FORMAT_R32_SFLOAT;
    case 2:
      return VK_FORMAT_R32G32_SFLOAT;
    case 4:
      return VK_FORMAT_R32G32B32A32_SFLOAT;
    default:
      std::unreachable();
  }
}

template <std::size_t Count>
constexpr std::array<VkVertexInputAttributeDescription, Count> Attributes(
  const std::array<InstanceField, Count>& fields) {
  std::array<VkVertexInputAttributeDescription, Count> attributes{};
  for (uint32_t i = 0; i < Count; ++i) {
    attributes[i] = {i, 0, FormatOf(fields[i].floats), static_cast<uint32_t>(fields[i].offset)};
  }
  return attributes;
}

constexpr auto kRectAttributes = Attributes(kRectFields);
constexpr auto kStrokeAttributes = Attributes(kStrokeFields);
constexpr auto kGlyphAttributes = Attributes(kGlyphFields);
constexpr auto kPictureAttributes = Attributes(kPictureFields);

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

std::expected<std::unique_ptr<QuadPipeline>, Error> QuadPipeline::Create(
  VkDevice device, VkFormat format, const QuadShaders& shaders) {
  auto vertex = CreateShader(device, shaders.vertex);
  if (!vertex) {
    return std::unexpected(vertex.error());
  }
  auto fragment = CreateShader(device, shaders.fragment);
  if (!fragment) {
    return std::unexpected(fragment.error());
  }

  auto self = std::make_unique<QuadPipeline>();
  const VkPushConstantRange constants{
    .stageFlags = kConstantStages,
    .size = sizeof(Constants),
  };
  const VkPipelineLayoutCreateInfo layout_info{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
    .setLayoutCount = shaders.set_layout != VK_NULL_HANDLE ? 1U : 0U,
    .pSetLayouts = &shaders.set_layout,
    .pushConstantRangeCount = 1,
    .pPushConstantRanges = &constants,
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
    .stride = shaders.stride,
    .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE,
  };
  const VkPipelineVertexInputStateCreateInfo vertex_input{
    .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
    .vertexBindingDescriptionCount = 1,
    .pVertexBindingDescriptions = &binding,
    .vertexAttributeDescriptionCount = static_cast<uint32_t>(shaders.attributes.size()),
    .pVertexAttributeDescriptions = shaders.attributes.data(),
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

void QuadPipeline::Draw(VkCommandBuffer commands, VkBuffer instances, uint32_t first,
                        uint32_t count, VkExtent2D extent, const BatchClip& clip,
                        VkDescriptorSet set) const {
  const Constants constants{
    .viewport = {static_cast<float>(extent.width), static_cast<float>(extent.height)},
    .clip_rect = clip.rect,
    .clip_radii = clip.radii,
  };
  const VkViewport viewport{
    .width = constants.viewport[0], .height = constants.viewport[1], .maxDepth = 1};
  const PixelArea& scissor = clip.scissor;
  const VkRect2D area{
    .offset = {static_cast<int32_t>(scissor.x), static_cast<int32_t>(scissor.y)},
    .extent = {scissor.width, scissor.height},
  };
  const VkDeviceSize offset = 0;
  vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.get());
  vkCmdSetViewport(commands, 0, 1, &viewport);
  vkCmdSetScissor(commands, 0, 1, &area);
  vkCmdPushConstants(commands, layout_.get(), kConstantStages, 0, sizeof(constants), &constants);
  if (set != VK_NULL_HANDLE) {
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_.get(), 0, 1, &set, 0,
                            nullptr);
  }
  vkCmdBindVertexBuffers(commands, 0, 1, &instances, &offset);
  vkCmdDraw(commands, 4, count, 0, first);
}

Pipelines::PerFormat& Pipelines::Of(VkFormat format) {
  for (PerFormat& existing : formats_) {
    if (existing.format == format) {
      return existing;
    }
  }
  return formats_.emplace_back(PerFormat{.format = format});
}

std::expected<const QuadPipeline*, Error> Pipelines::GetOrCreate(
  std::unique_ptr<QuadPipeline>& pipeline, VkFormat format, const QuadShaders& shaders) {
  if (!pipeline) {
    auto created = QuadPipeline::Create(device_, format, shaders);
    if (!created) {
      return std::unexpected(created.error());
    }
    pipeline = std::move(*created);
  }
  return pipeline.get();
}

std::expected<const QuadPipeline*, Error> Pipelines::Rect(VkFormat format) {
  return GetOrCreate(Of(format).rect, format,
                     {.vertex = kRectVertexShader,
                      .fragment = kRectFragmentShader,
                      .stride = sizeof(RectInstance),
                      .attributes = kRectAttributes});
}

std::expected<const QuadPipeline*, Error> Pipelines::Stroke(VkFormat format) {
  return GetOrCreate(Of(format).stroke, format,
                     {.vertex = kStrokeVertexShader,
                      .fragment = kStrokeFragmentShader,
                      .stride = sizeof(StrokeInstance),
                      .attributes = kStrokeAttributes});
}

std::expected<const QuadPipeline*, Error> Pipelines::Glyph(VkFormat format,
                                                           VkDescriptorSetLayout set_layout) {
  return GetOrCreate(Of(format).glyph, format,
                     {.vertex = kGlyphVertexShader,
                      .fragment = kGlyphFragmentShader,
                      .stride = sizeof(GlyphInstance),
                      .attributes = kGlyphAttributes,
                      .set_layout = set_layout});
}

std::expected<const QuadPipeline*, Error> Pipelines::Picture(VkFormat format,
                                                             VkDescriptorSetLayout set_layout) {
  return GetOrCreate(Of(format).picture, format,
                     {.vertex = kPictureVertexShader,
                      .fragment = kPictureFragmentShader,
                      .stride = sizeof(PictureInstance),
                      .attributes = kPictureAttributes,
                      .set_layout = set_layout});
}

}  // namespace mimikit
