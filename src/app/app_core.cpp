#include "app/app_core.hpp"

#include <cstdlib>
#include <iostream>
#include <utility>

#include "mimikit/signal.hpp"

namespace mimikit {

AppCore::AppCore(std::unique_ptr<Platform> platform, std::unique_ptr<RenderThread> render_thread,
                 std::unique_ptr<FontProvider> fonts, AppOptions options)
    : options_(std::move(options)),
      platform_(std::move(platform)),
      fonts_(std::move(fonts)),
      shaper_(*fonts_),
      render_thread_(std::move(render_thread)) {
  if (!options_.on_error) {
    options_.on_error = [](const Error& error) { std::cerr << error.message << '\n'; };
  }
}

void AppCore::OpenWindow(WindowOptions options, const std::function<Element()>& build) {
  // Ends after the window is in the list.
  const Batch batch;
  const uint64_t id = ++last_window_id_;
  // A change only asks for a frame in a later task: it may come in the middle of an update, where
  // nothing must be painted.
  auto root = std::make_unique<Root>(
    shaper_, Untracked(build),
    [this, id] {
      Post([this, id] {
        if (const auto it = windows_.find(id); it != windows_.end()) {
          it->second.window->Invalidate();
        }
      });
    },
    [this](const Error& error) { Report(error); });
  auto window =
    Window::Create(*platform_, *render_thread_,
                   {.app_id = options_.id, .title = std::move(options.title), .size = options.size},
                   CallbacksFor(id));
  if (!window) {
    Report(window.error());
    return;
  }
  windows_.emplace(id, AppWindow{.root = std::move(root), .window = std::move(*window)});
}

int AppCore::Run() {
  if (!windows_.empty()) {
    if (const auto run = platform_->Run(); !run) {
      Report(run.error());
    }
  }
  return failed_ ? EXIT_FAILURE : EXIT_SUCCESS;
}

void AppCore::Quit() { platform_->Quit(); }

void AppCore::Post(std::move_only_function<void()> task) {
  platform_->Post([task = std::move(task)]() mutable {
    const Batch batch;
    task();
  });
}

WindowCallbacks AppCore::CallbacksFor(uint64_t id) {
  // A window calls these only while it is in the list. Each one that can reach code of the app runs
  // in a Batch.
  return {
    .paint =
      [this, id](Size size, Frame& frame) {
        const Batch batch;
        windows_.find(id)->second.root->Paint(size, frame);
      },
    .on_close_requested = [this, id] { CloseSoon(id); },
    // A Root opens a Batch for each event itself.
    .on_pointer =
      [this, id](const PointerEvent& event) { windows_.find(id)->second.root->OnPointer(event); },
    .on_scroll =
      [this, id](const ScrollEvent& event) { windows_.find(id)->second.root->OnScroll(event); },
    .on_key = [this, id](const KeyEvent& event) { windows_.find(id)->second.root->OnKey(event); },
    .on_focus_change =
      [this, id](bool focused) { windows_.find(id)->second.root->OnFocusChange(focused); },
    .on_error =
      [this, id](const Error& error) {
        // One report is enough for a window that is about to close.
        if (!windows_.find(id)->second.closing) {
          Report(error);
          CloseSoon(id);
        }
      }};
}

void AppCore::CloseSoon(uint64_t id) {
  AppWindow& window = windows_.find(id)->second;
  if (!window.closing) {
    window.closing = true;
    Post([this, id] { Close(id); });
  }
}

void AppCore::Close(uint64_t id) {
  // Taken out of the list first, so that the list is whole while the window is destroyed.
  windows_.extract(id);
  if (windows_.empty()) {
    platform_->Quit();
  }
}

void AppCore::Report(const Error& error) {
  const Batch batch;
  failed_ = true;
  options_.on_error(error);
}

}  // namespace mimikit
