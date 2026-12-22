#include "platform/wayland/task_queue.hpp"

#include <sys/eventfd.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <expected>
#include <memory>
#include <mutex>
#include <system_error>
#include <utility>
#include <vector>

#include "mimikit/error.hpp"

namespace mimikit {

std::expected<std::unique_ptr<TaskQueue>, Error> TaskQueue::Create() {
  const int fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  if (fd < 0) {
    return std::unexpected(
      Error{"cannot create an eventfd: " + std::system_category().message(errno)});
  }
  return std::unique_ptr<TaskQueue>(new TaskQueue(fd));
}

TaskQueue::~TaskQueue() { close(fd_); }

void TaskQueue::Push(Task task) {
  {
    const std::scoped_lock lock(mutex_);
    tasks_.push_back(std::move(task));
  }
  const uint64_t one = 1;
  // The only other failure, EAGAIN, means the counter is full, so the fd is readable anyway.
  while (write(fd_, &one, sizeof(one)) < 0 && errno == EINTR) {
  }
}

std::vector<TaskQueue::Task> TaskQueue::TakeAll() {
  // Reset the counter before taking the tasks: a push in between leaves the fd readable, which
  // costs one empty pass, while the other order could leave a task waiting.
  uint64_t count = 0;
  // EAGAIN means nothing was pushed since the last call.
  while (read(fd_, &count, sizeof(count)) < 0 && errno == EINTR) {
  }
  const std::scoped_lock lock(mutex_);
  return std::exchange(tasks_, {});
}

}  // namespace mimikit
