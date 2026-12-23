#ifndef MIMIKIT_RENDERER_VULKAN_WARNINGS_HPP_
#define MIMIKIT_RENDERER_VULKAN_WARNINGS_HPP_

#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "mimikit/error.hpp"

namespace mimikit {

// What a renderer left out of its frames, each message once: most causes come back in every frame.
// Not thread-safe.
class Warnings {
 public:
  void Add(Error warning) {
    if (seen_.insert(warning.message).second) {
      waiting_.push_back(std::move(warning));
    }
  }

  // Returns those added since the last call.
  std::vector<Error> Take() { return std::exchange(waiting_, {}); }

 private:
  std::unordered_set<std::string> seen_;
  std::vector<Error> waiting_;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_WARNINGS_HPP_
