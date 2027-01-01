#include "app/app_core.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "mimikit/signal.hpp"
#include "ui/style.hpp"

namespace mimikit {
namespace {

constexpr float kLeastZoom = 0.5F;
constexpr float kMostZoom = 3;

}  // namespace

AppCore::AppCore(std::unique_ptr<Platform> platform, std::unique_ptr<RenderThread> render_thread,
                 std::unique_ptr<FontProvider> fonts, AppOptions options, size_t worker_threads)
    : options_(std::move(options)),
      dark_([scheme = options_.color_scheme, system = system_dark_] {
        const ColorScheme chosen = scheme.get();
        return chosen == ColorScheme::kSystem ? system.get() : chosen == ColorScheme::kDark;
      }),
      themes_([dark = dark_, accent = options_.accent, background = options_.background,
               sidebar = options_.sidebar, sidebar_text = options_.sidebar_text,
               text = options_.text, secondary_text = options_.secondary_text,
               error = options_.error, card = options_.card, border = options_.border,
               hovered_row = options_.hovered_row, selected_row = options_.selected_row] {
        return ThemesOf(dark.get(), {.base = {.background = background.get(),
                                              .sidebar = sidebar.get(),
                                              .text = text.get(),
                                              .secondary_text = secondary_text.get(),
                                              .error = error.get(),
                                              .card = card.get(),
                                              .border = border.get(),
                                              .hovered_row = hovered_row.get(),
                                              .selected_row = selected_row.get()},
                                     .accent = accent.get(),
                                     .sidebar_text = sidebar_text.get()});
      }),
      zoom_([zoom = options_.zoom] {
        const float chosen = zoom.get();
        return std::isnan(chosen) ? 1 : std::clamp(chosen, kLeastZoom, kMostZoom);
      }),
      platform_(std::move(platform)),
      workers_(*platform_, worker_threads),
      fonts_(std::move(fonts)),
      shaper_(*fonts_),
      render_thread_(std::move(render_thread)) {
  if (!options_.on_error) {
    options_.on_error = [](const Error& error) { std::cerr << error.message << '\n'; };
  }
  if (!options_.on_warning) {
    options_.on_warning = [](const Error& warning) {
      std::cerr << "warning: " << warning.message << '\n';
    };
  }
  render_thread_->WatchWarnings(
    [this](const Error& warning) { Post([this, warning] { options_.on_warning(warning); }); });
  theme_effect_.emplace([this] {
    const Themes chosen = themes_.get();
    const bool reduced_motion = reduced_motion_.get();
    for (auto& [id, window] : windows_) {
      window.root->set_themes(chosen);
      window.root->set_reduced_motion(reduced_motion);
    }
  });
  if (!options_.zoom.is_constant()) {
    // In a later task, as nothing must be painted in an update.
    zoom_effect_.emplace([this] {
      zoom_.get();
      Post([this] { ApplyZoom(); });
    });
  }
  // Holds the signal and not the app, which the platform may outlive.
  platform_->WatchSettings(
    [dark = system_dark_, reduced_motion = reduced_motion_](const SystemSettings& settings) {
      const Batch batch;
      dark.set(settings.dark);
      reduced_motion.set(settings.reduced_motion);
    });
}

AppCore::~AppCore() {
  // The app may keep the handles.
  for (const auto& [id, window] : windows_) {
    window.handle.link_->app = nullptr;
  }
  // What the widgets tell the app as they go, it hears once all of them are gone.
  const Batch batch;
  // A popup goes before its window, as the window system wants it.
  windows_.erase(popup_);
  windows_.clear();
}

void WindowHandle::Activate(std::string token) const {
  if (link_->app != nullptr) {
    link_->app->ActivateWindow(link_->window, std::move(token));
  }
}

void AppCore::ActivateWindow(uint64_t id, std::string token) {
  windows_.find(id)->second.window->Activate(std::move(token));
}

void WindowHandle::ClearFocus() const {
  if (link_->app != nullptr) {
    link_->app->ClearFocus(link_->window);
  }
}

void AppCore::ClearFocus(uint64_t id) { windows_.find(id)->second.root->ClearFocus(); }

const AppCore::AppWindow* AppCore::Find(const std::optional<WindowHandle>& handle) const {
  if (!handle || handle->link_->app != this) {
    return nullptr;
  }
  const auto it = windows_.find(handle->link_->window);
  return it != windows_.end() ? &it->second : nullptr;
}

void AppCore::OpenWindow(WindowOptions options, const std::function<Element()>& build) {
  // Ends after the window is in the list.
  const Batch batch;
  const uint64_t id = ++last_window_id_;
  // At least 1, as it is the least size of a fixed window, where 0 would be none.
  const Size size{.width = std::max({1.0F, options.size.width, options.min_size.width}),
                  .height = std::max({1.0F, options.size.height, options.min_size.height})};
  auto host = std::make_unique<WindowHost>(*this, id);
  auto root = std::make_unique<Root>(shaper_, *host, Untracked(build));
  const AppWindow* parent = Find(options.parent);
  const std::string title = Untracked([&options] { return options.title.get(); });
  WindowCallbacks callbacks = CallbacksFor(id);
  callbacks.on_fullscreen = [fullscreen = options.fullscreen](bool now) {
    const Batch update;
    fullscreen.set(now);
  };
  callbacks.on_maximized = [maximized = options.maximized](bool now) {
    const Batch update;
    maximized.set(now);
  };
  auto window =
    Window::Create(*platform_, *render_thread_,
                   {.app_id = options_.id,
                    .title = title,
                    .size = size,
                    .limits = {.min_size = options.resizable ? options.min_size : size,
                               .fixed = !options.resizable,
                               .title_bar_height = style::kTitleBarHeight,
                               .title_bar_min_width = style::kTitleBarMinWidth},
                    .parent = parent != nullptr ? parent->window->platform_window() : nullptr,
                    .fullscreen = options.fullscreen.Peek(),
                    .maximized = options.maximized.Peek()},
                   zoom_.Peek(), std::move(callbacks));
  if (!window) {
    options.open.set(false);
    Report(window.error());
    return;
  }
  root->set_themes(themes_.Peek());
  root->set_reduced_motion(reduced_motion_.Peek());
  root->set_text_menu(options_.text_menu);
  root->set_title(title);
  root->set_title_bar_labels(options_.title_bar);
  root->set_shortcuts(std::move(options.shortcuts));
  (*window)->SetAccessibleSource(root.get());  // Which outlives the window.
  if (options.hide_idle_pointer) {
    (*window)->HideIdlePointer();
  }
  std::optional<Effect> title_effect;
  if (!options.title.is_constant()) {
    title_effect.emplace(
      [source = std::move(options.title), shown = window->get(), bar = root.get()] {
        const std::string now = source.get();
        shown->SetTitle(now);
        bar->set_title(now);
      });
  }
  Effect fullscreen_effect([source = std::move(options.fullscreen), shown = window->get()] {
    shown->SetFullscreen(source.get());
  });
  Effect maximized_effect([source = std::move(options.maximized), shown = window->get()] {
    shown->SetMaximized(source.get());
  });
  AppWindow& added = windows_
                       .emplace(id, AppWindow{.host = std::move(host),
                                              .root = std::move(root),
                                              .window = std::move(*window),
                                              .on_close = std::move(options.on_close),
                                              .title_effect = std::move(title_effect),
                                              .fullscreen_effect = std::move(fullscreen_effect),
                                              .maximized_effect = std::move(maximized_effect),
                                              .open = options.open,
                                              .handle = std::move(options.handle)})
                       .first->second;
  added.handle.link_->app = this;
  added.handle.link_->window = id;
  added.open_effect.emplace([this, id, open = std::move(options.open)] {
    if (!open.get()) {
      CloseSoon(id);
    }
  });
}

void AppCore::ApplyZoom() {
  const float zoom = zoom_.Peek();
  // A popup was made for a place that moves away.
  if (popup_ != 0 && windows_.find(popup_)->second.window->zoom() != zoom) {
    Close(popup_);
  }
  std::vector<uint64_t> ids;
  ids.reserve(windows_.size());
  for (const auto& [id, window] : windows_) {
    ids.push_back(id);
  }
  // By id, as it paints, which may open another one.
  for (const uint64_t id : ids) {
    if (const auto it = windows_.find(id); it != windows_.end()) {
      // The pointer rests on the screen, and nothing tells where it is until it moves.
      it->second.root->ScalePointer(it->second.window->zoom() / zoom);
      it->second.window->SetZoom(zoom);
    }
  }
}

void AppCore::WindowHost::Invalidate() {
  // A change only asks for a frame in a later task: it may come in the middle of an update, where
  // nothing must be painted.
  app_.Post([&app = app_, id = id_] {
    if (const auto it = app.windows_.find(id); it != app.windows_.end()) {
      it->second.window->Invalidate();
    }
  });
}

void AppCore::WindowHost::InvalidateAt(std::chrono::steady_clock::time_point when) {
  app_.platform_->PostAt(when, [&app = app_, id = id_] {
    if (const auto it = app.windows_.find(id); it != app.windows_.end()) {
      it->second.root->Invalidate();
    }
  });
}

Window* AppCore::WindowHost::window() const {
  const auto it = app_.windows_.find(id_);
  return it != app_.windows_.end() ? it->second.window.get() : nullptr;
}

void AppCore::WindowHost::SetCursor(CursorShape shape) {
  if (Window* shown = window()) {
    shown->SetCursor(shape);
  }
}

void AppCore::WindowHost::SetTextInput(TextInputClient* client) {
  if (Window* shown = window()) {
    shown->SetTextInput(client);
  }
}

void AppCore::WindowHost::TextInputChanged(TextChangeCause cause) {
  if (Window* shown = window()) {
    shown->TextInputChanged(cause);
  }
}

void AppCore::WindowHost::AccessibleChanged() {
  if (Window* shown = window()) {
    shown->AccessibleChanged();
  }
}

void AppCore::WindowHost::SetClipboard(ClipboardKind kind, std::string text) {
  if (Window* shown = window()) {
    shown->SetClipboard(kind, std::move(text));
  }
}

void AppCore::WindowHost::RequestPaste(ClipboardKind kind) {
  if (Window* shown = window()) {
    shown->RequestPaste(kind);
  }
}

void AppCore::WindowHost::OpenPopup(const Rect& anchor, Size size, Element content) {
  app_.OpenPopup(id_, {.anchor = anchor, .size = size}, std::move(content));
}

bool AppCore::WindowHost::MovePopup(const Rect& anchor) {
  const AppWindow* popup = app_.PopupOf(id_);
  return popup != nullptr && popup->window->Reposition(anchor);
}

void AppCore::WindowHost::ClosePopup() {
  if (app_.PopupOf(id_) != nullptr) {
    app_.CloseSoon(app_.popup_);
  }
}

void AppCore::WindowHost::StartMove() {
  if (Window* shown = window()) {
    shown->StartMove();
  }
}

void AppCore::WindowHost::StartResize(WindowEdge edge) {
  if (Window* shown = window()) {
    shown->StartResize(edge);
  }
}

void AppCore::WindowHost::MinimizeWindow() {
  if (Window* shown = window()) {
    shown->Minimize();
  }
}

void AppCore::WindowHost::ToggleMaximized() {
  if (Window* shown = window()) {
    shown->ToggleMaximized();
  }
}

void AppCore::WindowHost::ShowWindowMenu(Point position) {
  if (Window* shown = window()) {
    shown->ShowMenu(position);
  }
}

void AppCore::WindowHost::OnError(const Error& error) { app_.Report(error); }

int AppCore::Run() {
  while (!quit_ && (!windows_.empty() || !options_.quit_with_last_window)) {
    last_window_closed_ = false;
    running_ = true;
    const auto run = platform_->Run();
    running_ = false;
    if (!run || quit_) {
      EndHolds();
    }
    if (!run) {
      Report(run.error());
      break;
    }
    // Closing the last window ends the platform's Run, but a task of the same turn of the loop may
    // have opened another one. The fake platform of the tests also returns when nothing waits.
    if (!last_window_closed_) {
      break;
    }
  }
  quit_ = false;
  return failed_ ? EXIT_FAILURE : EXIT_SUCCESS;
}

void AppCore::Quit() {
  quit_ = true;
  // Told outside of its Run, the platform would end a later one.
  if (running_) {
    platform_->Quit();
  }
}

void AppCore::SetClipboard(std::string text) {
  if (const auto it = windows_.find(used_); it != windows_.end()) {
    it->second.window->SetClipboard(ClipboardKind::kClipboard, std::move(text));
  }
}

void AppCore::Post(std::move_only_function<void()> task) {
  platform_->Post([task = std::move(task)] mutable {
    const Batch batch;
    task();
  });
}

void AppCore::PostNotice(std::move_only_function<void()> task) {
  notices_.push_back(std::move(task));
  Post([this] {
    if (!notices_.empty()) {
      std::move_only_function<void()> next = std::move(notices_.front());
      notices_.pop_front();
      next();
    }
  });
}

void AppCore::EndHolds() {
  const Batch batch;
  for (const auto& [id, window] : windows_) {
    window.root->GiveUpHolds();
  }
  // Swapped out first, as each may lead to others.
  std::deque<std::move_only_function<void()>> notices;
  notices.swap(notices_);
  for (std::move_only_function<void()>& notice : notices) {
    notice();
  }
}

Timer AppCore::PostAfter(std::chrono::milliseconds delay, std::move_only_function<void()> task) {
  auto waiting = std::make_shared<std::move_only_function<void()>>(std::move(task));
  const Timer timer(waiting);
  // A year is as good as forever, and cannot overflow.
  delay = std::clamp<std::chrono::milliseconds>(delay, std::chrono::milliseconds(0),
                                                std::chrono::years(1));
  platform_->PostAt(platform_->Now() + delay, [waiting = std::move(waiting)] {
    // Taken out first, as it may cancel its own timer.
    if (std::move_only_function<void()> due = std::exchange(*waiting, nullptr)) {
      const Batch batch;
      due();
    }
  });
  return timer;
}

void Timer::Cancel() const {
  if (const std::shared_ptr<Task> task = task_.lock()) {
    // Emptied first, as the end of the task may come back here.
    const Task cancelled = std::exchange(*task, nullptr);
  }
}

void AppCore::ShowFileDialog(const FileDialogOptions& options, FileDialogDone done) {
  auto in_batch = [done = std::move(done)](FilesResult result,
                                           std::optional<size_t> filter) mutable {
    const Batch batch;
    done(std::move(result), filter);
  };
  if (const auto it = windows_.find(used_); it != windows_.end()) {
    it->second.window->ShowFileDialog(options, std::move(in_batch));
  } else {
    platform_->ShowFileDialog(nullptr, options, std::move(in_batch));
  }
}

OpenUrlDone AppCore::Telling(OpenUrlDone done) {
  return [this, done = std::move(done)](std::expected<void, Error> result) mutable {
    const Batch batch;
    if (done) {
      done(std::move(result));
    } else if (!result) {
      options_.on_warning(result.error());
    }
  };
}

void AppCore::OpenUrl(const std::string& url, OpenUrlDone done) {
  if (const auto it = windows_.find(used_); it != windows_.end()) {
    it->second.window->OpenUrl(url, Telling(std::move(done)));
  } else {
    platform_->OpenUrl(nullptr, url, Telling(std::move(done)));
  }
}

void AppCore::OpenPath(const std::string& path, OpenUrlDone done) {
  auto work = [path] { return OpenForReading(path); };
  auto opened = [this, done = std::move(done)](std::expected<UniqueFd, Error> file) mutable {
    if (!file) {
      Telling(std::move(done))(
        std::unexpected(Error{"cannot open the file: " + file.error().message}));
    } else if (const auto it = windows_.find(used_); it != windows_.end()) {
      it->second.window->OpenFile(std::move(*file), Telling(std::move(done)));
    } else {
      platform_->OpenFile(nullptr, std::move(*file), Telling(std::move(done)));
    }
  };
  Spawn(std::make_unique<detail::FunctionJob<decltype(work), decltype(opened)>>(std::move(work),
                                                                                std::move(opened)));
}

WindowCallbacks AppCore::CallbacksFor(uint64_t id) {
  // A window calls these only while it is in the list. Each one that can reach code of the app runs
  // in a Batch.
  return {
    .paint =
      [this, id](const WindowMetrics& metrics, Frame& frame) {
        const AppWindow& window = windows_.find(id)->second;
        // With the size that it belongs to.
        window.root->set_frame(metrics.frame);
        window.root->Paint(metrics.size, frame);
        // Whatever assistive technology can read of a window asks for a frame when it changes, or
        // tells it by itself.
        window.window->AccessibleChanged();
      },
    .on_close_requested = [this, id] { AskToClose(id); },
    .on_configure =
      [this, id](const WindowMetrics& metrics) {
        // The app may have given the handle to another window since.
        if (WindowHandle::Link& link = *windows_.find(id)->second.handle.link_; link.window == id) {
          const Batch batch;
          link.active.set(metrics.frame.active);
        }
      },
    // A Root opens a Batch itself, to paint and for each event.
    .on_pointer =
      [this, id](const PointerEvent& event) {
        if (id != popup_ && event.action == PointerAction::kPress) {
          used_ = id;
          if (popup_ != 0) {
            CloseSoon(popup_);
          }
        }
        // Another window of the app is used as if there were no popup.
        if (PopupOf(id) != nullptr && event.action != PointerAction::kLeave) {
          windows_.find(id)->second.root->TrackPointer(event.position);
          return;
        }
        windows_.find(id)->second.root->OnPointer(event);
      },
    // Also while the window has a popup, which then follows what opened it.
    .on_scroll =
      [this, id](const ScrollEvent& event) { windows_.find(id)->second.root->OnScroll(event); },
    .on_files_over =
      [this, id](std::optional<Point> position) {
        return windows_.find(id)->second.root->OnFilesOver(position);
      },
    .on_files_dropped =
      [this, id](Point position, const std::vector<std::string>& paths) {
        windows_.find(id)->second.root->OnFilesDropped(position, paths);
      },
    .on_key =
      [this, id](const KeyEvent& event) {
        // Not every window system gives the popup the focus.
        const AppWindow* popup = PopupOf(id);
        (popup != nullptr ? *popup : windows_.find(id)->second).root->OnKey(event);
      },
    .on_focus_change =
      [this, id](bool focused) {
        if (focused) {
          used_ = id;
        }
        ChangeFocus(id, focused);
      },
    .on_text_input =
      [this, id](const TextInputEdit& edit) { windows_.find(id)->second.root->OnTextInput(edit); },
    .on_text_input_lost = [this, id] { windows_.find(id)->second.root->OnTextInputLost(); },
    .on_paste = [this,
                 id](const std::string& text) { windows_.find(id)->second.root->OnPaste(text); },
    .on_error =
      [this, id](const Error& error) {
        // One report is enough for a window that is about to close.
        if (!windows_.find(id)->second.closing) {
          Report(error);
          CloseSoon(id);
        }
      }};
}

void AppCore::OpenPopup(uint64_t parent, const PopupOptions& options, Element content) {
  const auto found = windows_.find(parent);
  const auto refuse = [this, parent] {
    // Later, as the widget is still opening it.
    Post([this, parent] {
      if (const auto it = windows_.find(parent); it != windows_.end()) {
        it->second.root->OnPopupClosed();
      }
    });
  };
  if (found == windows_.end() || popup_exists_) {
    refuse();
    return;
  }
  const uint64_t id = ++last_window_id_;
  auto host = std::make_unique<WindowHost>(*this, id);
  auto root = std::make_unique<Root>(shaper_, *host, std::move(content));
  auto window = Window::CreatePopup(*platform_, *render_thread_, *found->second.window, options,
                                    PopupCallbacksFor(id));
  if (!window) {
    Report(window.error());
    refuse();
    return;
  }
  popup_ = id;
  popup_parent_ = parent;
  popup_exists_ = true;
  root->set_themes(themes_.Peek());
  root->set_reduced_motion(reduced_motion_.Peek());
  root->set_popup();
  (*window)->SetAccessibleSource(root.get());  // Which outlives the window.
  windows_.emplace(
    id, AppWindow{.host = std::move(host), .root = std::move(root), .window = std::move(*window)});
}

AppCore::AppWindow* AppCore::PopupOf(uint64_t id) {
  return popup_ != 0 && popup_parent_ == id ? &windows_.find(popup_)->second : nullptr;
}

WindowCallbacks AppCore::PopupCallbacksFor(uint64_t id) {
  WindowCallbacks callbacks = CallbacksFor(id);
  callbacks.on_focus_change = [this, id](bool focused) {
    ChangeFocus(id, focused);
    if (!focused) {
      CloseSoon(id);
    }
  };
  callbacks.on_gone = [this] { popup_exists_ = false; };
  return callbacks;
}

void AppCore::ChangeFocus(uint64_t id, bool focused) {
  const AppWindow& window = windows_.find(id)->second;
  window.root->OnFocusChange(focused);
  window.window->AccessibleChanged();  // Which may need no frame.
}

void AppCore::AskToClose(uint64_t id) {
  const AppWindow& window = windows_.find(id)->second;
  if (window.closing) {
    return;
  }
  {
    // The app may look for what would be lost, also by an effect, which runs at the end of this.
    const Batch edit;
    window.root->FinishEdit();
  }
  const Batch batch;
  if (!window.on_close || window.on_close()) {
    CloseSoon(id);
  }
}

void AppCore::CloseSoon(uint64_t id) {
  AppWindow& window = windows_.find(id)->second;
  if (!window.closing) {
    window.closing = true;
    Post([this, id] { Close(id); });
  }
}

void AppCore::Close(uint64_t id) {
  if (PopupOf(id) != nullptr) {
    Close(popup_);  // Before its window, as the window system wants it.
  }
  // Taken out of the list first, so that the list is whole while the window is destroyed.
  auto closed = windows_.extract(id);
  if (closed.empty()) {
    return;  // A popup that went with its window.
  }
  closed.mapped().open_effect.reset();  // It looks for the window in the list.
  // Unless another window has the handle by now.
  if (WindowHandle::Link& link = *closed.mapped().handle.link_; link.window == id) {
    link.app = nullptr;
    link.active.set(false);
  }
  if (closed.mapped().open) {
    closed.mapped().open->set(false);
  }
  if (id == popup_) {
    popup_ = 0;
    if (const auto parent = windows_.find(popup_parent_); parent != windows_.end()) {
      parent->second.root->OnPopupClosed();
    }
  }
  closed = {};  // Its widgets let go of their bitmaps.
  render_thread_->ReleaseUnused();
  if (windows_.empty() && options_.quit_with_last_window) {
    last_window_closed_ = true;
    platform_->Quit();
  }
}

void AppCore::Report(const Error& error) {
  const Batch batch;
  failed_ = true;
  options_.on_error(error);
}

}  // namespace mimikit
