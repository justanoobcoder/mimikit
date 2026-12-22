#include "renderer/vulkan/check.hpp"

#include <string>

namespace mimikit {

std::unexpected<Error> Fail(std::string_view call, VkResult result) {
  return std::unexpected(
    Error{std::string(call) + " failed: VkResult " + std::to_string(static_cast<int>(result))});
}

}  // namespace mimikit
