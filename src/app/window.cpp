#include "app/window.hpp"

#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mimikit {
namespace {

Point Zoomed(Point point, float zoom) { return {.x = point.x * zoom, .y = point.y * zoom}; }

Size Zoomed(Size size, float zoom) {
  return {.width = size.width * zoom, .height = size.height * zoom};
}

Rect Zoomed(const Rect& rect, float zoom) {
  return {.x = rect.x * zoom,
          .y = rect.y * zoom,
          .width = rect.width * zoom,
          .height = rect.height * zoom};
}

// The same for the size of a window or popup, in whole pixels. The platform would round it, and a
// little less than the content needs would let it scroll or change its layout.
Size ZoomedUp(Size size, float zoom) {
  constexpr float kError = 0.001F;  // Of a product that is a whole number, and more.
  const Size zoomed = Zoomed(size, zoom);
  return {.width = std::ceil(zoomed.width - kError), .height = std::ceil(zoomed.height - kError)};
}

WindowLimits Zoomed(const WindowLimits& limits, float zoom) {
  return {.min_size = ZoomedUp(limits.min_size, zoom),
          .fixed = limits.fixed,
          .title_bar_height = limits.title_bar_height * zoom,
          .title_bar_min_width = limits.title_bar_min_width * zoom};
}

// A text field as the platform sees it. `zoom` is that of the window, which outlives this.
class ZoomedTextInput final : public TextInputClient {
 public:
  ZoomedTextInput(const TextInputClient& client, const float& zoom)
      : client_(client), zoom_(zoom) {}

  const std::string& text() const override { return client_.text(); }
  TextSelection selection() const override { return client_.selection(); }
  Rect GetCaretRect() const override { return Zoomed(client_.GetCaretRect(), zoom_); }
  bool password() const override { return client_.password(); }
  bool multiline() const override { return client_.multiline(); }

 private:
  const TextInputClient& client_;
  const float& zoom_;
};

// The same for the content of a window.
class ZoomedSource final : public AccessibleSource {
 public:
  ZoomedSource(AccessibleSource& source, const float& zoom) : source_(source), zoom_(zoom) {}

  AccessibleTree GetAccessibleTree() const override {
    AccessibleTree tree = source_.GetAccessibleTree();
    for (AccessibleNode& node : tree.nodes) {
      node.bounds = Zoomed(node.bounds, zoom_);
    }
    return tree;
  }
  std::optional<AccessibleText> GetAccessibleText(AccessibleId id) const override {
    return source_.GetAccessibleText(id);
  }
  Rect GetAccessibleTextBounds(AccessibleId id, TextRange range) const override {
    return Zoomed(source_.GetAccessibleTextBounds(id, range), zoom_);
  }
  TextRange GetAccessibleLine(AccessibleId id, size_t offset) const override {
    return source_.GetAccessibleLine(id, offset);
  }
  std::optional<size_t> GetAccessibleOffsetAt(AccessibleId id, Point point) const override {
    return source_.GetAccessibleOffsetAt(id, Zoomed(point, 1 / zoom_));
  }
  bool IsUnder(AccessibleId id, Point point) const override {
    return source_.IsUnder(id, Zoomed(point, 1 / zoom_));
  }
  bool Perform(AccessibleId id, const AccessibleAction& action) override {
    return source_.Perform(id, action);
  }

 private:
  AccessibleSource& source_;
  const float& zoom_;
};

}  // namespace

std::expected<std::unique_ptr<Window>, Error> Window::Create(Platform& platform,
                                                             RenderThread& render_thread,
                                                             const PlatformWindowOptions& options,
                                                             float zoom,
                                                             WindowCallbacks callbacks) {
  // Not make_unique: the constructor is private.
  std::unique_ptr<Window> window(new Window(platform, render_thread, zoom, std::move(callbacks)));
  window->limits_ = options.limits;
  window->fullscreen_ = options.fullscreen;
  window->maximized_ = options.maximized;
  PlatformWindowOptions zoomed = options;
  zoomed.size = ZoomedUp(options.size, zoom);
  zoomed.limits = Zoomed(options.limits, zoom);
  if (auto adopted = window->Adopt(platform.CreateWindow(zoomed, window.get())); !adopted) {
    return std::unexpected(std::move(adopted).error());
  }
  return window;
}

std::expected<std::unique_ptr<Window>, Error> Window::CreatePopup(Platform& platform,
                                                                  RenderThread& render_thread,
                                                                  Window& parent,
                                                                  const PopupOptions& options,
                                                                  WindowCallbacks callbacks) {
  std::unique_ptr<Window> window(
    new Window(platform, render_thread, parent.zoom_, std::move(callbacks)));
  const PopupOptions zoomed{.anchor = Zoomed(options.anchor, parent.zoom_),
                            .size = ZoomedUp(options.size, parent.zoom_)};
  if (auto adopted =
        window->Adopt(platform.CreatePopup(*parent.platform_window_, zoomed, window.get()));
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

Window::Window(Platform& platform, RenderThread& render_thread, float zoom,
               WindowCallbacks callbacks)
    : platform_(platform),
      render_thread_(render_thread),
      callbacks_(std::move(callbacks)),
      zoom_(zoom) {}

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

void Window::SetZoom(float zoom) {
  if (zoom == zoom_) {
    return;
  }
  const float change = zoom_ / zoom;
  metrics_.size = Zoomed(metrics_.size, change);
  metrics_.scale /= change;
  zoom_ = zoom;
  dirty_ = true;
  // This may draw already, if the window grows.
  platform_window_->SetLimits(Zoomed(limits_, zoom_));
  DrawIfNeeded();
}

void Window::SetTitle(std::string title) { platform_window_->SetTitle(std::move(title)); }

void Window::SetFullscreen(bool fullscreen) {
  if (std::exchange(fullscreen_, fullscreen) != fullscreen) {
    platform_window_->SetFullscreen(fullscreen);
    WakePointer();
  }
}

void Window::SetMaximized(bool maximized) {
  if (std::exchange(maximized_, maximized) != maximized) {
    platform_window_->SetMaximized(maximized);
  }
}

void Window::StartMove() { platform_window_->StartMove(); }

void Window::StartResize(WindowEdge edge) { platform_window_->StartResize(edge); }

void Window::Minimize() { platform_window_->Minimize(); }

void Window::ToggleMaximized() { platform_window_->ToggleMaximized(); }

void Window::Activate(std::string token) { platform_window_->Activate(std::move(token)); }

void Window::ShowMenu(Point position) { platform_window_->ShowMenu(Zoomed(position, zoom_)); }

void Window::SetCursor(CursorShape shape) {
  cursor_ = shape;
  if (!pointer_hidden_) {
    platform_window_->SetCursor(shape);
  }
}

void Window::HideIdlePointer() {
  hides_idle_pointer_ = true;
  WakePointer();
}

void Window::WakePointer() {
  pointer_woke_ = platform_.Now();
  SetPointerHidden(false);
  WatchPointer();
}

void Window::WatchPointer() {
  if (!hides_idle_pointer_ || !fullscreen_ || !pointer_ || pointer_watched_) {
    return;
  }
  pointer_watched_ = true;
  // Not one task for each movement: it looks whether there was one meanwhile, and then waits again.
  platform_.PostAt(pointer_woke_ + kIdleBeforeHiding, [weak = std::weak_ptr<Window*>(self_)] {
    const auto self = weak.lock();
    if (!self) {
      return;
    }
    Window& window = **self;
    window.pointer_watched_ = false;
    if (window.platform_.Now() < window.pointer_woke_ + kIdleBeforeHiding) {
      window.WatchPointer();
    } else if (window.fullscreen_ && window.pointer_) {
      window.SetPointerHidden(true);
    }
  });
}

void Window::SetPointerHidden(bool hidden) {
  if (std::exchange(pointer_hidden_, hidden) != hidden) {
    platform_window_->SetCursor(hidden ? CursorShape::kHidden : cursor_);
  }
}

bool Window::Reposition(const Rect& anchor) {
  return platform_window_->Reposition(Zoomed(anchor, zoom_));
}

void Window::SetTextInput(TextInputClient* client) {
  if (client == text_input_) {
    return;
  }
  text_input_ = client;
  std::unique_ptr<TextInputClient> zoomed;
  if (client != nullptr) {
    zoomed = std::make_unique<ZoomedTextInput>(*client, zoom_);
  }
  // The platform uses the old one until it is told.
  platform_window_->SetTextInput(zoomed.get());
  zoomed_text_input_ = std::move(zoomed);
}

void Window::TextInputChanged(TextChangeCause cause) { platform_window_->TextInputChanged(cause); }

void Window::SetAccessibleSource(AccessibleSource* source) {
  std::unique_ptr<AccessibleSource> zoomed;
  if (source != nullptr) {
    zoomed = std::make_unique<ZoomedSource>(*source, zoom_);
  }
  platform_window_->SetAccessibleSource(zoomed.get());
  zoomed_source_ = std::move(zoomed);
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
  metrics_.size = Zoomed(metrics.size, 1 / zoom_);
  metrics_.scale = metrics.scale * zoom_;
  configured_ = true;
  if (callbacks_.on_configure) {
    callbacks_.on_configure(metrics_);
  }
  Invalidate();
}

void Window::OnFrameDone() {
  frame_in_flight_ = false;
  DrawIfNeeded();
}

void Window::OnCloseRequested() { callbacks_.on_close_requested(); }

void Window::OnFullscreen(bool fullscreen) {
  // Kept first, so that an owner who passes it back asks for nothing.
  if (std::exchange(fullscreen_, fullscreen) == fullscreen) {
    return;
  }
  WakePointer();
  if (callbacks_.on_fullscreen) {
    callbacks_.on_fullscreen(fullscreen);
  }
}

void Window::OnMaximized(bool maximized) {
  if (std::exchange(maximized_, maximized) != maximized && callbacks_.on_maximized) {
    callbacks_.on_maximized(maximized);
  }
}

void Window::OnPointer(const PointerEvent& event) {
  if (callbacks_.on_pointer) {
    PointerEvent zoomed = event;
    zoomed.position = Zoomed(event.position, 1 / zoom_);
    callbacks_.on_pointer(zoomed);
  }
  // Last, so that a hidden pointer comes back with the shape for where it is now.
  const std::optional<Point> before = pointer_;
  pointer_ = event.action == PointerAction::kLeave ? std::nullopt : std::optional(event.position);
  // A window system may repeat the position of a pointer that rests.
  if (event.action != PointerAction::kMove || pointer_ != before) {
    WakePointer();
  }
}

void Window::OnScroll(const ScrollEvent& event) {
  if (callbacks_.on_scroll) {
    ScrollEvent zoomed = event;
    zoomed.position = Zoomed(event.position, 1 / zoom_);
    zoomed.delta = Zoomed(event.delta, 1 / zoom_);
    zoomed.velocity = Zoomed(event.velocity, 1 / zoom_);
    callbacks_.on_scroll(zoomed);
  }
  WakePointer();
}

bool Window::OnFilesOver(std::optional<Point> position) {
  if (position) {
    position = Zoomed(*position, 1 / zoom_);
  }
  return callbacks_.on_files_over && callbacks_.on_files_over(position);
}

void Window::OnFilesDropped(Point position, const std::vector<std::string>& paths) {
  if (callbacks_.on_files_dropped) {
    callbacks_.on_files_dropped(Zoomed(position, 1 / zoom_), paths);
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
