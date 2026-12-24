#include "app/render_thread.hpp"

#include <utility>

namespace mimikit {

RenderThread::RenderThread(RendererFactory create_renderer)
    : thread_([this, create_renderer = std::move(create_renderer)] mutable {
        RunJobs(std::move(create_renderer));
      }) {}

RenderThread::~RenderThread() {
  {
    const std::scoped_lock lock(mutex_);
    stopping_ = true;
  }
  wake_.notify_one();
  thread_.join();
}

void RenderThread::WatchWarnings(ErrorCallback on_warning) {
  Enqueue([this, on_warning = std::move(on_warning)] mutable {
    on_warning_ = std::move(on_warning);
    for (const Error& warning : std::exchange(creation_warnings_, {})) {
      on_warning_(warning);
    }
  });
}

RenderThread::TargetId RenderThread::AddTarget(const NativeSurface& surface,
                                               ErrorCallback on_error) {
  const TargetId id = next_id_++;
  Enqueue([this, id, surface, on_error = std::move(on_error)] mutable {
    Target& entry = targets_[id];
    entry.on_error = std::move(on_error);
    if (!renderer_) {
      entry.on_error(renderer_.error());
      return;
    }
    auto target = (*renderer_)->CreateTarget(surface);
    if (!target) {
      entry.on_error(target.error());
      return;
    }
    entry.target = std::move(*target);
  });
  return id;
}

void RenderThread::RemoveTarget(TargetId id, std::move_only_function<void()> on_removed) {
  {
    const std::scoped_lock lock(mutex_);
    closing_.insert(id);
  }
  Enqueue([this, id, on_removed = std::move(on_removed)] mutable {
    targets_.erase(id);
    {
      const std::scoped_lock lock(mutex_);
      closing_.erase(id);
    }
    on_removed();
  });
}

void RenderThread::ReleaseUnused() {
  Enqueue([] {});  // The queue runs empty once more.
}

void RenderThread::Submit(TargetId id, Frame frame,
                          std::move_only_function<void()> before_present) {
  Enqueue([this, id, frame = std::move(frame), before_present = std::move(before_present)] mutable {
    {
      // A window that was closed must not flash up.
      const std::scoped_lock lock(mutex_);
      if (closing_.contains(id)) {
        return;
      }
    }
    const auto it = targets_.find(id);
    if (it == targets_.end() || !it->second.target) {
      return;
    }
    if (const auto drawn = it->second.target->Draw(frame, std::move(before_present)); !drawn) {
      it->second.on_error(drawn.error());
    }
    if (on_warning_) {
      for (const Error& warning : (*renderer_)->TakeWarnings()) {
        on_warning_(warning);
      }
    }
  });
}

void RenderThread::Enqueue(Job job) {
  {
    const std::scoped_lock lock(mutex_);
    jobs_.push_back(std::move(job));
  }
  wake_.notify_one();
}

void RenderThread::RunJobs(RendererFactory create_renderer) {
  renderer_ = create_renderer(creation_warnings_);
  std::unique_lock lock(mutex_);
  bool worked = false;  // A job ran since the renderer was last asked to release.
  while (true) {
    // Once for each time the queue runs empty, so an idle window wakes nothing.
    if (worked && jobs_.empty() && !stopping_ && renderer_) {
      lock.unlock();
      (*renderer_)->ReleaseUnused();
      worked = false;
      lock.lock();
      continue;  // Jobs may have come meanwhile.
    }
    wake_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
    if (jobs_.empty()) {
      break;
    }
    Job job = std::move(jobs_.front());
    jobs_.pop_front();
    lock.unlock();
    job();
    job = nullptr;  // Captures may be large, or refer to things that are about to go away.
    worked = true;
    lock.lock();
  }
  lock.unlock();
  // Graphics objects are destroyed on the thread that used them.
  targets_.clear();
  if (renderer_) {
    renderer_->reset();
  }
}

}  // namespace mimikit
