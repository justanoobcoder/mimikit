#ifndef MIMIKIT_APP_RENDER_THREAD_HPP_
#define MIMIKIT_APP_RENDER_THREAD_HPP_

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "mimikit/error.hpp"
#include "renderer/renderer.hpp"
#include "scene/frame.hpp"

namespace mimikit {

// Runs a renderer on its own thread, so the UI thread never waits for the GPU. The public methods
// are for the UI thread and only queue work, except where noted.
class RenderThread {
 public:
  using TargetId = uint32_t;
  // Adds to `warnings` what the user should know although there is a renderer.
  using RendererFactory = std::move_only_function<std::expected<std::unique_ptr<Renderer>, Error>(
    std::vector<Error>& warnings)>;
  using ErrorCallback = std::move_only_function<void(const Error&)>;

  // Starts the thread, which first calls `create_renderer`: connecting to the GPU driver is slow,
  // and the window can be set up meanwhile. If it fails, every target reports the error.
  explicit RenderThread(RendererFactory create_renderer);

  RenderThread(const RenderThread&) = delete;
  RenderThread& operator=(const RenderThread&) = delete;

  // Finishes the queued work, then destroys the renderer. All targets must have been removed.
  ~RenderThread();

  // Calls `on_warning` on the render thread with each warning: first those from creating the
  // renderer, then those of the renderer, after the frame that caused them.
  void WatchWarnings(ErrorCallback on_warning);

  // Creates a drawing surface. `on_error` runs on the render thread, once per failure to create the
  // target or draw a frame.
  TargetId AddTarget(const NativeSurface& surface, ErrorCallback on_error);

  // Drops the target's queued frames and destroys it, then runs `on_removed` on the render thread.
  // The native surface must live until then.
  void RemoveTarget(TargetId id, std::move_only_function<void()> on_removed);

  // Has the renderer release what nobody uses any more, after the queued work. The thread does that
  // by itself each time its queue runs empty, so this is only needed after something was let go of
  // without queueing work, such as the bitmaps of the widgets of a closed window.
  void ReleaseUnused();

  // Draws `frame`. See `RenderTarget::Draw` for `before_present`, which runs on the render thread.
  void Submit(TargetId id, Frame frame, std::move_only_function<void()> before_present);

 private:
  using Job = std::move_only_function<void()>;

  struct Target {
    std::unique_ptr<RenderTarget> target;  // Null if it could not be created.
    ErrorCallback on_error;
  };

  void Enqueue(Job job);
  void RunJobs(RendererFactory create_renderer);

  TargetId next_id_ = 0;

  // Used only by the render thread.
  std::expected<std::unique_ptr<Renderer>, Error> renderer_;
  std::unordered_map<TargetId, Target> targets_;
  std::vector<Error> creation_warnings_;  // Until `WatchWarnings`.
  ErrorCallback on_warning_;              // Null until `WatchWarnings`.

  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<Job> jobs_;  // Guarded by `mutex_`.
  // Targets with a removal in the queue. Guarded by `mutex_`.
  std::unordered_set<TargetId> closing_;
  bool stopping_ = false;  // Guarded by `mutex_`.

  std::thread thread_;  // Last, so that it starts when everything above exists.
};

}  // namespace mimikit

#endif  // MIMIKIT_APP_RENDER_THREAD_HPP_
