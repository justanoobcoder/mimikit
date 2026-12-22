#include "app/window.hpp"

#include <utility>

namespace mimikit {

std::expected<std::unique_ptr<Window>, Error> Window::Create(Platform& platform,
                                                             RenderThread& render_thread,
                                                             const WindowOptions& options,
                                                             WindowCallbacks callbacks) {
  // Not make_unique: the constructor is private.
  std::unique_ptr<Window> window(new Window(render_thread, std::move(callbacks)));
  auto platform_window = platform.CreateWindow(options, window.get());
  if (!platform_window) {
    return std::unexpected(std::move(platform_window).error());
  }
  window->platform_window_ = std::move(*platform_window);

  const std::weak_ptr<Window*> weak = window->self_;
  window->target_ = render_thread.AddTarget(window->platform_window_->native_surface(),
                                            [&platform, weak](const Error& error) {
                                              platform.Post([weak, error] {
                                                if (const auto self = weak.lock()) {
                                                  (*self)->callbacks_.on_error(error);
                                                }
                                              });
                                            });
  return window;
}

Window::Window(RenderThread& render_thread, WindowCallbacks callbacks)
    : render_thread_(render_thread), callbacks_(std::move(callbacks)) {}

Window::~Window() {
  if (platform_window_) {
    render_thread_.RemoveTarget(target_);
  }
}

void Window::Invalidate() {
  dirty_ = true;
  DrawIfNeeded();
}

void Window::OnConfigure(const WindowMetrics& metrics) {
  metrics_ = metrics;
  configured_ = true;
  Invalidate();
}

void Window::OnFrameDone() {
  frame_in_flight_ = false;
  DrawIfNeeded();
}

void Window::OnCloseRequested() { callbacks_.on_close_requested(); }

void Window::DrawIfNeeded() {
  if (!configured_ || !dirty_ || frame_in_flight_) {
    return;
  }
  dirty_ = false;
  frame_in_flight_ = true;
  Frame frame{.pixel_size = metrics_.pixel_size, .scale = metrics_.scale};
  callbacks_.paint(metrics_.size, frame);
  render_thread_.Submit(target_, std::move(frame), platform_window_->PrepareCommit());
}

}  // namespace mimikit
