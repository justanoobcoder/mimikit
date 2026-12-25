#ifndef MIMIKIT_APP_WORKER_POOL_HPP_
#define MIMIKIT_APP_WORKER_POOL_HPP_

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "mimikit/app.hpp"
#include "platform/platform.hpp"

namespace mimikit {

// The threads that run the jobs of an app. A job runs on one of them, in the order queued, and goes
// back to the UI thread through the platform, where it finishes and is destroyed. The public
// functions are for the UI thread.
class WorkerPool {
 public:
  static constexpr size_t kMaxThreads = 4;

  // `platform` must outlive the pool. With `max_threads` 0, jobs wait for RunNext.
  explicit WorkerPool(Platform& platform, size_t max_threads = kMaxThreads)
      : platform_(platform), max_threads_(max_threads) {}
  WorkerPool(const WorkerPool&) = delete;
  WorkerPool& operator=(const WorkerPool&) = delete;
  // Drops the jobs that wait, then waits for those that run.
  ~WorkerPool();

  void Queue(std::unique_ptr<detail::Job> job);
  // Only without threads: runs the job that waits longest on this thread, and has it finish as any
  // other. Returns whether there was one.
  bool RunNext();

 private:
  void RunJobs();
  // Has `job`, which has run, finish and go on the UI thread, which alone may destroy it.
  void PostFinish(std::unique_ptr<detail::Job> job);

  Platform& platform_;
  const size_t max_threads_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<std::unique_ptr<detail::Job>> jobs_;  // Guarded by `mutex_`.
  size_t busy_ = 0;                                // Threads running a job. Guarded by `mutex_`.
  bool stopping_ = false;                          // Guarded by `mutex_`.
  std::vector<std::thread> threads_;               // Used only by the UI thread.
};

}  // namespace mimikit

#endif  // MIMIKIT_APP_WORKER_POOL_HPP_
