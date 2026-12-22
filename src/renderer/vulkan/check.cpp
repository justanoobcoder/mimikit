#include "renderer/vulkan/check.hpp"

#include <algorithm>
#include <string>

namespace mimikit {

std::unexpected<Error> Fail(std::string_view call, VkResult result) {
  return std::unexpected(
    Error{std::string(call) + " failed: VkResult " + std::to_string(static_cast<int>(result))});
}

bool HasExtension(const std::vector<VkExtensionProperties>& extensions, std::string_view name) {
  return std::ranges::any_of(extensions, [name](const VkExtensionProperties& extension) {
    return name == extension.extensionName;
  });
}

}  // namespace mimikit
