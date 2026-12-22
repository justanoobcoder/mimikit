#ifndef MIMIKIT_RENDERER_VULKAN_DELETION_QUEUE_HPP_
#define MIMIKIT_RENDERER_VULKAN_DELETION_QUEUE_HPP_

#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace mimikit {

// Keeps objects alive until the GPU reached a value of the timeline semaphore. Not thread-safe.
class DeletionQueue {
 public:
  // Takes ownership of `object`, to be destroyed once the timeline reached `value`.
  template <typename T>
  void Push(uint64_t value, T object) {
    // The closure is never called: destroying it destroys the object.
    entries_.push_back({value, [object = std::move(object)] {}});
  }

  // Destroys the objects whose value is at most `completed`.
  void Collect(uint64_t completed) {
    std::erase_if(entries_, [completed](const Entry& entry) { return entry.value <= completed; });
  }

  // Destroys everything. Only when the GPU is idle.
  void Clear() { entries_.clear(); }

 private:
  struct Entry {
    uint64_t value;
    std::move_only_function<void()> owner;
  };

  std::vector<Entry> entries_;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_VULKAN_DELETION_QUEUE_HPP_
