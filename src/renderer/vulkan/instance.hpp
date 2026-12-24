#ifndef MIMIKIT_RENDERER_VULKAN_INSTANCE_HPP_
#define MIMIKIT_RENDERER_VULKAN_INSTANCE_HPP_

#include <expected>
#include <functional>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include <vulkan/vulkan.h>

#include "mimikit/error.hpp"
#include "renderer/vulkan/vulkan_renderer.hpp"

namespace mimikit {

// The Vulkan instance with its debug messenger.
class Instance {
 public:
  static std::expected<std::unique_ptr<Instance>, Error> Create(
    const VulkanRendererOptions& options);
  Instance(const Instance&) = delete;
  Instance& operator=(const Instance&) = delete;
  ~Instance();

  VkInstance handle() const { return instance_; }
  // The enabled surface maintenance extensions, KHR and EXT, as far as the loader has them. They
  // decide which swapchain ones a device can have.
  std::span<const std::string_view> surface_maintenance() const { return surface_maintenance_; }

 private:
  Instance() = default;

  // Stays at one address: the messenger points at it.
  std::function<void(std::string_view)> on_message_;
  std::vector<std::string_view> surface_maintenance_;
  VkInstance instance_ = VK_NULL_HANDLE;
  VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_INSTANCE_HPP_
