#include "renderer/vulkan/instance.hpp"

#include <algorithm>
#include <vector>

#include "renderer/vulkan/check.hpp"

namespace mimikit {
namespace {

constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";

VKAPI_ATTR VkBool32 VKAPI_CALL OnDebugMessage(VkDebugUtilsMessageSeverityFlagBitsEXT /*severity*/,
                                              VkDebugUtilsMessageTypeFlagsEXT /*types*/,
                                              const VkDebugUtilsMessengerCallbackDataEXT* data,
                                              void* user_data) {
  const auto& on_message = *static_cast<std::function<void(std::string_view)>*>(user_data);
  if (on_message) {
    on_message(data->pMessage);
  }
  return VK_FALSE;
}

bool HasExtension(const std::vector<VkExtensionProperties>& extensions, std::string_view name) {
  return std::ranges::any_of(extensions, [name](const VkExtensionProperties& extension) {
    return name == extension.extensionName;
  });
}

}  // namespace

std::expected<std::unique_ptr<Instance>, Error> Instance::Create(
  const VulkanRendererOptions& options) {
  std::unique_ptr<Instance> self(new Instance());
  self->on_message_ = options.on_validation_message;

  auto available = Enumerate<VkExtensionProperties>(
    "vkEnumerateInstanceExtensionProperties", [](uint32_t* count, VkExtensionProperties* items) {
      return vkEnumerateInstanceExtensionProperties(nullptr, count, items);
    });
  if (!available) {
    return std::unexpected(available.error());
  }

  // vulkan_wayland.h needs Wayland's types, so the name is spelled out.
  std::vector<const char*> extensions = {VK_KHR_SURFACE_EXTENSION_NAME, "VK_KHR_wayland_surface"};
  for (const char* name :
       {VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME, VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME}) {
    if (HasExtension(*available, name) &&
        HasExtension(*available, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME)) {
      extensions.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
      extensions.push_back(name);
      self->surface_maintenance_ = name;
      break;
    }
  }

  std::vector<const char*> layers;
  VkDebugUtilsMessengerCreateInfoEXT messenger{
    .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
    .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
    // Not GENERAL: that is the loader talking about its own configuration.
    .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                   VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
    .pfnUserCallback = OnDebugMessage,
    .pUserData = &self->on_message_,
  };
  if (options.validation) {
    auto installed = Enumerate<VkLayerProperties>(
      "vkEnumerateInstanceLayerProperties", [](uint32_t* count, VkLayerProperties* items) {
        return vkEnumerateInstanceLayerProperties(count, items);
      });
    if (!installed) {
      return std::unexpected(installed.error());
    }
    if (std::ranges::none_of(*installed, [](const VkLayerProperties& layer) {
          return std::string_view(layer.layerName) == kValidationLayer;
        })) {
      return std::unexpected(Error{"the Vulkan validation layer is not installed"});
    }
    layers.push_back(kValidationLayer);
    extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
  }

  const VkApplicationInfo application{
    .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
    .pEngineName = "mimikit",
    .apiVersion = VK_API_VERSION_1_3,
  };
  const VkInstanceCreateInfo info{
    .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
    // Chained here too, to hear about creating and destroying the instance itself.
    .pNext = options.validation ? &messenger : nullptr,
    .pApplicationInfo = &application,
    .enabledLayerCount = static_cast<uint32_t>(layers.size()),
    .ppEnabledLayerNames = layers.data(),
    .enabledExtensionCount = static_cast<uint32_t>(extensions.size()),
    .ppEnabledExtensionNames = extensions.data(),
  };
  if (const VkResult result = vkCreateInstance(&info, nullptr, &self->instance_);
      result != VK_SUCCESS) {
    return Fail("vkCreateInstance", result);
  }

  if (options.validation) {
    const auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
      vkGetInstanceProcAddr(self->instance_, "vkCreateDebugUtilsMessengerEXT"));
    if (create == nullptr) {
      return std::unexpected(Error{"vkCreateDebugUtilsMessengerEXT is missing"});
    }
    if (const VkResult result = create(self->instance_, &messenger, nullptr, &self->messenger_);
        result != VK_SUCCESS) {
      return Fail("vkCreateDebugUtilsMessengerEXT", result);
    }
  }
  return self;
}

Instance::~Instance() {
  if (messenger_ != VK_NULL_HANDLE) {
    const auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
      vkGetInstanceProcAddr(instance_, "vkDestroyDebugUtilsMessengerEXT"));
    if (destroy != nullptr) {
      destroy(instance_, messenger_, nullptr);
    }
  }
  if (instance_ != VK_NULL_HANDLE) {
    vkDestroyInstance(instance_, nullptr);
  }
}

}  // namespace mimikit
