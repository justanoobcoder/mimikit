#include "app/window.hpp"

#include <utility>

namespace mimikit {

std::expected<std::unique_ptr<Window>, Error> Window::Create(Platform& platform,
                                                             RenderThread& render_thread,
                                                             const PlatformWindowOptions& options,
                                                             WindowCallbacks callbacks) {
  // Not make_unique: the constructor is private.
  std::unique_ptr<Window> window(new Window(platform, render_thread, std::move(callbacks)));
  if (auto adopted = window->Adopt(platform.CreateWindow(options, window.get())); !adopted) {
    return std::unexpected(std::move(adopted).error());
  }
  return window;
}

std::expected<std::unique_ptr<Window>, Error> Window::CreatePopup(Platform& platform,
                                                                  RenderThread& render_thread,
                                                                  Window& parent,
                                                                  const PopupOptions& options,
                                                                  WindowCallbacks callbacks) {
  std::unique_ptr<Window> window(new Window(platform, render_thread, std::move(callbacks)));
  if (auto adopted =
        window->Adopt(platform.CreatePopup(*parent.platform_window_, options, window.get()));
      !adopted) {
    return std::unexpected(std::move(adopted).error());
  }
  return window;
}

std::expected<void, Error> Window::Adopt(
  std::expected<std::unique_ptr<PlatformWindow>, Error> made) {
  if (!made) {
    return std::unexpected(std::move(made).error());
  }
  platform_window_ = std::move(*made);
  target_ = render_thread_.AddTarget(
    platform_window_->native_surface(),
    [&platform = platform_, weak = std::weak_ptr<Window*>(self_)](const Error& error) {
      platform.Post([weak, error] {
        if (const auto self = weak.lock()) {
          (*self)->callbacks_.on_error(error);
        }
      });
    });
  return {};
}

Window::Window(Platform& platform, RenderThread& render_thread, WindowCallbacks callbacks)
    : platform_(platform), render_thread_(render_thread), callbacks_(std::move(callbacks)) {}

Window::~Window() {
  if (!platform_window_) {
    return;
  }
  platform_window_->DetachDelegate();
  render_thread_.RemoveTarget(target_, [&platform = platform_, window = std::move(platform_window_),
                                        gone = std::move(callbacks_.on_gone)] mutable {
    // Windows belong to the UI thread, so the last owner is a task there.
    platform.Post([window = std::move(window), gone = std::move(gone)] mutable {
      window.reset();
      if (gone) {
        gone();
      }
    });
  });
}

void Window::Invalidate() {
  dirty_ = true;
  DrawIfNeeded();
}

void Window::SetTitle(std::string title) { platform_window_->SetTitle(std::move(title)); }

void Window::StartMove() { platform_window_->StartMove(); }

void Window::StartResize(WindowEdge edge) { platform_window_->StartResize(edge); }

void Window::Minimize() { platform_window_->Minimize(); }

void Window::ToggleMaximized() { platform_window_->ToggleMaximized(); }

void Window::Activate(std::string token) { platform_window_->Activate(std::move(token)); }

void Window::ShowMenu(Point position) { platform_window_->ShowMenu(position); }

void Window::SetCursor(CursorShape shape) { platform_window_->SetCursor(shape); }

bool Window::Reposition(const Rect& anchor) { return platform_window_->Reposition(anchor); }

void Window::SetTextInput(TextInputClient* client) { platform_window_->SetTextInput(client); }

void Window::TextInputChanged(TextChangeCause cause) { platform_window_->TextInputChanged(cause); }

void Window::SetAccessibleSource(AccessibleSource* source) {
  platform_window_->SetAccessibleSource(source);
}

void Window::AccessibleChanged() { platform_window_->AccessibleChanged(); }

void Window::SetClipboard(ClipboardKind kind, std::string text) {
  platform_window_->SetClipboard(kind, std::move(text));
}

void Window::RequestPaste(ClipboardKind kind) { platform_window_->RequestPaste(kind); }

void Window::ShowFileDialog(const FileDialogOptions& options, FileDialogDone done) {
  platform_.ShowFileDialog(platform_window_.get(), options, std::move(done));
}

void Window::OpenUrl(const std::string& url, OpenUrlDone done) {
  platform_.OpenUrl(platform_window_.get(), url, std::move(done));
}

void Window::OpenFile(UniqueFd file, OpenUrlDone done) {
  platform_.OpenFile(platform_window_.get(), std::move(file), std::move(done));
}

void Window::OnConfigure(const WindowMetrics& metrics) {
  metrics_ = metrics;
  configured_ = true;
  if (callbacks_.on_configure) {
    callbacks_.on_configure(metrics);
  }
  Invalidate();
}

void Window::OnFrameDone() {
  frame_in_flight_ = false;
  DrawIfNeeded();
}

void Window::OnCloseRequested() { callbacks_.on_close_requested(); }

void Window::OnPointer(const PointerEvent& event) {
  if (callbacks_.on_pointer) {
    callbacks_.on_pointer(event);
  }
}

void Window::OnScroll(const ScrollEvent& event) {
  if (callbacks_.on_scroll) {
    callbacks_.on_scroll(event);
  }
}

bool Window::OnFilesOver(std::optional<Point> position) {
  return callbacks_.on_files_over && callbacks_.on_files_over(position);
}

void Window::OnFilesDropped(Point position, const std::vector<std::string>& paths) {
  if (callbacks_.on_files_dropped) {
    callbacks_.on_files_dropped(position, paths);
  }
}

void Window::OnKey(const KeyEvent& event) {
  if (callbacks_.on_key) {
    callbacks_.on_key(event);
  }
}

void Window::OnFocusChange(bool focused) {
  if (callbacks_.on_focus_change) {
    callbacks_.on_focus_change(focused);
  }
}

void Window::OnTextInput(const TextInputEdit& edit) {
  if (callbacks_.on_text_input) {
    callbacks_.on_text_input(edit);
  }
}

void Window::OnTextInputLost() {
  if (callbacks_.on_text_input_lost) {
    callbacks_.on_text_input_lost();
  }
}

void Window::OnPaste(const std::string& text) {
  if (callbacks_.on_paste) {
    callbacks_.on_paste(text);
  }
}

void Window::DrawIfNeeded() {
  if (!configured_ || !dirty_ || frame_in_flight_) {
    return;
  }
  dirty_ = false;
  frame_in_flight_ = true;
  Frame frame{.pixel_size = metrics_.pixel_size, .scale = metrics_.scale};
  callbacks_.paint(metrics_, frame);
  render_thread_.Submit(target_, std::move(frame), platform_window_->PrepareCommit());
}

}  // namespace mimikit
