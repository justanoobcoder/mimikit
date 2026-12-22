#ifndef MIMIKIT_RENDERER_VULKAN_OFFSCREEN_HPP_
#define MIMIKIT_RENDERER_VULKAN_OFFSCREEN_HPP_

#include <expected>

#include "mimikit/error.hpp"
#include "renderer/renderer.hpp"
#include "renderer/vulkan/device.hpp"
#include "renderer/vulkan/frame_slot.hpp"
#include "renderer/vulkan/rect_pipeline.hpp"
#include "scene/frame.hpp"

namespace mimikit {

// Draws `frame` into a new image, waits for the GPU and reads the pixels back.
std::expected<Image, Error> DrawOffscreen(Device& device, FrameSlot& slot, RectPipelines& pipelines,
                                          const Frame& frame);

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_OFFSCREEN_HPP_
