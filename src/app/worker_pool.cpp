#include "app/worker_pool.hpp"

#include <utility>

#include "mimikit/signal.hpp"

namespace mimikit {

WorkerPool::~WorkerPool() {
  std::deque<std::unique_ptr<detail::Job>> dropped;
  {
    const std::scoped_lock lock(mutex_);
    stopping_ = true;
    dropped.swap(jobs_);
  }
  wake_.notify_all();
  // Outside the lock, as this runs destructors of the app.
  dropped.clear();
  for (std::thread& thread : threads_) {
    thread.join();
  }
}

void WorkerPool::Queue(std::unique_ptr<detail::Job> job) {
  {
    const std::scoped_lock lock(mutex_);
    jobs_.push_back(std::move(job));
    // Also counts the threads that are still starting.
    const size_t idle = threads_.size() - busy_;
    if (jobs_.size() > idle && threads_.size() < max_threads_) {
      threads_.emplace_back([this] { RunJobs(); });
    }
  }
  wake_.notify_one();
}

bool WorkerPool::RunNext() {
  std::unique_ptr<detail::Job> job;
  {
    const std::scoped_lock lock(mutex_);
    if (jobs_.empty()) {
      return false;
    }
    job = std::move(jobs_.front());
    jobs_.pop_front();
  }
  // Outside the lock, as it is code of the app.
  job->Run();
  PostFinish(std::move(job));
  return true;
}

void WorkerPool::RunJobs() {
  std::unique_lock lock(mutex_);
  while (true) {
    wake_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
    if (stopping_) {
      return;
    }
    std::unique_ptr<detail::Job> job = std::move(jobs_.front());
    jobs_.pop_front();
    ++busy_;
    lock.unlock();
    job->Run();
    lock.lock();
    --busy_;
    // Under the lock, so that this thread counts as idle when `done` spawns the next job.
    PostFinish(std::move(job));
  }
}

void WorkerPool::PostFinish(std::unique_ptr<detail::Job> job) {
  platform_.Post([job = std::move(job)] {
    const Batch batch;
    job->Finish();
  });
}

}  // namespace mimikit
