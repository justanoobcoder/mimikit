#ifndef MIMIKIT_RENDERER_VULKAN_CHECK_HPP_
#define MIMIKIT_RENDERER_VULKAN_CHECK_HPP_

#include <cstdint>
#include <expected>
#include <string_view>
#include <vector>

#include <vulkan/vulkan.h>

#include "mimikit/error.hpp"

namespace mimikit {

// The failure of the Vulkan or VMA function `call`, ready to return from any `std::expected`.
std::unexpected<Error> Fail(std::string_view call, VkResult result);

// Returns whether the list from an extension query contains `name`.
bool HasExtension(const std::vector<VkExtensionProperties>& extensions, std::string_view name);

// Runs Vulkan's two-call enumeration: `query(count, items)`, which returns a `VkResult`.
template <typename T, typename Query>
std::expected<std::vector<T>, Error> Enumerate(std::string_view call, Query query) {
  std::vector<T> items;
  uint32_t count = 0;
  VkResult result = VK_SUCCESS;
  // VK_INCOMPLETE means the list grew between the two calls.
  do {
    result = query(&count, static_cast<T*>(nullptr));
    if (result != VK_SUCCESS) {
      return Fail(call, result);
    }
    items.resize(count);
    result = query(&count, items.data());
  } while (result == VK_INCOMPLETE);
  if (result != VK_SUCCESS) {
    return Fail(call, result);
  }
  items.resize(count);
  return items;
}

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_CHECK_HPP_
