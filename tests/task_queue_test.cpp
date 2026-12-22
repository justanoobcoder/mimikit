#include "platform/wayland/task_queue.hpp"

#include <poll.h>

#include <thread>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

namespace mimikit {
namespace {

bool Readable(const TaskQueue& queue) {
  pollfd fd = {.fd = queue.fd(), .events = POLLIN, .revents = 0};
  return poll(&fd, 1, 0) == 1;
}

void RunAll(std::vector<TaskQueue::Task> tasks) {
  for (auto& task : tasks) {
    task();
  }
}

TEST_CASE("tasks come out in the order pushed, and the fd tells whether any wait") {
  auto created = TaskQueue::Create();
  REQUIRE(created);
  TaskQueue& queue = **created;
  CHECK_FALSE(Readable(queue));

  std::vector<int> ran;
  queue.Push([&ran] { ran.push_back(1); });
  std::thread([&queue, &ran] { queue.Push([&ran] { ran.push_back(2); }); }).join();
  CHECK(Readable(queue));

  RunAll(queue.TakeAll());
  CHECK(ran == std::vector{1, 2});
  CHECK_FALSE(Readable(queue));
  CHECK(queue.TakeAll().empty());
}

TEST_CASE("a task pushed by a running task waits for the next pass") {
  auto created = TaskQueue::Create();
  REQUIRE(created);
  TaskQueue& queue = **created;
  int runs = 0;
  queue.Push([&queue, &runs] {
    ++runs;
    queue.Push([&runs] { ++runs; });
  });

  RunAll(queue.TakeAll());
  CHECK(runs == 1);
  CHECK(Readable(queue));
  RunAll(queue.TakeAll());
  CHECK(runs == 2);
}

}  // namespace
}  // namespace mimikit
