#ifndef MIMIKIT_PLATFORM_WAYLAND_TASK_QUEUE_HPP_
#define MIMIKIT_PLATFORM_WAYLAND_TASK_QUEUE_HPP_

#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "mimikit/error.hpp"

namespace mimikit {

// Tasks handed to an event loop from any thread. The loop polls `fd()`, which is readable while
// tasks wait, and runs what `TakeAll` returns. `Push` is thread-safe; the rest belongs to the loop.
class TaskQueue {
 public:
  using Task = std::move_only_function<void()>;

  static std::expected<std::unique_ptr<TaskQueue>, Error> Create();

  TaskQueue(const TaskQueue&) = delete;
  TaskQueue& operator=(const TaskQueue&) = delete;
  ~TaskQueue();

  int fd() const { return fd_; }

  void Push(Task task);

  // Returns the waiting tasks in the order pushed. Tasks pushed after this wait for the next call,
  // so a task that pushes itself again cannot keep the loop from other events.
  std::vector<Task> TakeAll();

 private:
  explicit TaskQueue(int fd) : fd_(fd) {}

  const int fd_;  // An eventfd.
  std::mutex mutex_;
  std::vector<Task> tasks_;  // Guarded by `mutex_`.
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_WAYLAND_TASK_QUEUE_HPP_
