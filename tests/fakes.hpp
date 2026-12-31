#ifndef MIMIKIT_TESTS_FAKES_HPP_
#define MIMIKIT_TESTS_FAKES_HPP_

// A window system and a renderer that only record what they are asked to do.

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "app/render_thread.hpp"
#include "core/accessibility.hpp"
#include "core/input.hpp"
#include "core/text_input.hpp"
#include "mimikit/error.hpp"
#include "platform/platform.hpp"
#include "renderer/renderer.hpp"
#include "scene/frame.hpp"

namespace mimikit {

// What happened to the fakes, in order. Both threads add to it.
class EventLog {
 public:
  void Add(std::string event) {
    const std::scoped_lock lock(mutex_);
    events_.push_back(std::move(event));
  }
  std::vector<std::string> Take() {
    const std::scoped_lock lock(mutex_);
    return std::exchange(events_, {});
  }

 private:
  std::mutex mutex_;
  std::vector<std::string> events_;  // Guarded by `mutex_`.
};

class FakePlatformWindow final : public PlatformWindow {
 public:
  // Adds `name` to `events` when it is destroyed.
  FakePlatformWindow(int* commits, std::vector<CursorShape>* cursors, EventLog* events,
                     std::string name)
      : commits_(commits), cursors_(cursors), events_(events), name_(std::move(name)) {}
  FakePlatformWindow(const FakePlatformWindow&) = delete;
  FakePlatformWindow& operator=(const FakePlatformWindow&) = delete;
  ~FakePlatformWindow() override { events_->Add(name_); }

  NativeSurface native_surface() const override { return {}; }
  void DetachDelegate() override { events_->Add("delegate"); }
  void SetTitle(std::string title) override { events_->Add("title " + title); }
  void SetLimits(const WindowLimits& limits) override {
    events_->Add("limits");
    this->limits = limits;
    if (on_limits) {
      on_limits();
    }
  }
  void SetCursor(CursorShape shape) override { cursors_->push_back(shape); }
  void StartMove() override { events_->Add("move"); }
  void StartResize(WindowEdge /*edge*/) override { events_->Add("resize"); }
  void Minimize() override { events_->Add("minimize"); }
  void ToggleMaximized() override { events_->Add("toggle maximized"); }
  void SetFullscreen(bool fullscreen) override {
    events_->Add(fullscreen ? "fullscreen" : "no fullscreen");
  }
  void SetMaximized(bool maximized) override {
    events_->Add(maximized ? "maximized" : "not maximized");
  }
  void Activate(std::string token) override { events_->Add("activate " + token); }
  void ShowMenu(Point /*position*/) override { events_->Add("menu"); }
  bool Reposition(const Rect& anchor) override {
    events_->Add("reposition " + std::to_string(static_cast<int>(anchor.y)));
    return true;
  }
  void SetTextInput(TextInputClient* client) override {
    events_->Add(client != nullptr ? "text input" : "no text input");
    text_input = client;
  }
  void TextInputChanged(TextChangeCause /*cause*/) override { events_->Add("text changed"); }
  void SetAccessibleSource(AccessibleSource* source) override { accessible = source; }
  void AccessibleChanged() override { ++accessible_changes; }
  void SetClipboard(ClipboardKind kind, std::string text) override {
    events_->Add((kind == ClipboardKind::kPrimary ? "select " : "copy ") + text);
  }
  void RequestPaste(ClipboardKind kind) override {
    events_->Add(kind == ClipboardKind::kPrimary ? "paste selection" : "paste");
  }
  std::move_only_function<void()> PrepareCommit() override {
    return [commits = commits_] { ++*commits; };
  }

  AccessibleSource* accessible = nullptr;
  TextInputClient* text_input = nullptr;
  WindowLimits limits;
  std::function<void()> on_limits;  // For a window that grows.
  int accessible_changes = 0;

 private:
  int* commits_;
  std::vector<CursorShape>* cursors_;
  EventLog* events_;
  std::string name_;
};

// A window system driven by the test, which calls the delegate itself.
class FakePlatform final : public Platform {
 public:
  explicit FakePlatform(EventLog* events) : events_(events) {}

  std::expected<std::unique_ptr<PlatformWindow>, Error> CreateWindow(
    const PlatformWindowOptions& options, WindowDelegate* delegate) override {
    return Create(options, delegate, "window");
  }
  // Popups are in the lists of the windows too.
  std::expected<std::unique_ptr<PlatformWindow>, Error> CreatePopup(
    PlatformWindow& /*parent*/, const PopupOptions& options, WindowDelegate* delegate) override {
    popups.push_back(options);
    return Create({.size = options.size}, delegate, "popup");
  }
  // The test calls `settings` itself.
  void WatchSettings(std::function<void(const SystemSettings&)> handler) override {
    settings = std::move(handler);
  }
  // The test calls `done` itself.
  void ShowFileDialog(PlatformWindow* parent, const FileDialogOptions& options,
                      FileDialogDone done) override {
    file_dialogs.push_back({.parent = parent, .options = options, .done = std::move(done)});
  }
  // As for `ShowFileDialog`.
  void OpenUrl(PlatformWindow* parent, const std::string& url, OpenUrlDone done) override {
    links.push_back({.parent = parent, .url = url, .done = std::move(done)});
  }
  void OpenFile(PlatformWindow* parent, UniqueFd file, OpenUrlDone done) override {
    std::string text(100, '\0');
    text.resize(
      static_cast<size_t>(std::max<ssize_t>(read(file.get(), text.data(), text.size()), 0)));
    links.push_back({.parent = parent, .url = "file with " + text, .done = std::move(done)});
  }
  // Runs the tasks, including those they post, until none waits or one calls Quit.
  std::expected<void, Error> Run() override {
    ++runs;
    while (!quit_) {
      std::deque<std::move_only_function<void()>> tasks;
      {
        const std::scoped_lock lock(mutex_);
        tasks.swap(tasks_);
      }
      if (tasks.empty()) {
        break;
      }
      for (auto& task : tasks) {
        task();
      }
    }
    quit_ = false;
    if (lose_connection) {
      return std::unexpected(Error{"connection lost"});
    }
    return {};
  }
  void* native_display() const override { return nullptr; }
  void Quit() override {
    quit_ = true;
    ++quits;
  }
  void Post(std::move_only_function<void()> task) override {
    const std::scoped_lock lock(mutex_);
    tasks_.push_back(std::move(task));
    posted_.notify_one();
  }
  std::chrono::steady_clock::time_point Now() const override {
    return now.value_or(std::chrono::steady_clock::now());
  }
  // The test runs them itself.
  void PostAt(std::chrono::steady_clock::time_point when,
              std::move_only_function<void()> task) override {
    timers.emplace_back(when, std::move(task));
  }
  // Blocks until a task waits, for those that another thread posts.
  void WaitForTask() {
    std::unique_lock lock(mutex_);
    posted_.wait(lock, [this] { return !tasks_.empty(); });
  }

  PlatformWindow* window(size_t window) const { return made_.at(window); }
  // Of the windows in the order they were created, also the closed ones.
  WindowDelegate& delegate(size_t window) { return *delegates_.at(window); }
  WindowDelegate& delegate() { return *delegates_.back(); }
  const std::vector<PlatformWindowOptions>& windows() const { return windows_; }
  int commits() const { return commits_; }  // Read after `Finish`.
  // The shapes that all windows were given.
  const std::vector<CursorShape>& cursors() const { return cursors_; }

  struct FileDialog {
    PlatformWindow* parent = nullptr;
    FileDialogOptions options{};
    FileDialogDone done;
  };

  struct Link {
    PlatformWindow* parent = nullptr;
    std::string url{};
    OpenUrlDone done;
  };

  std::optional<std::chrono::steady_clock::time_point> now;  // Without it, the real time.
  std::vector<PopupOptions> popups;
  std::vector<FileDialog> file_dialogs;
  std::vector<Link> links;
  std::vector<std::pair<std::chrono::steady_clock::time_point, std::move_only_function<void()>>>
    timers;
  std::function<void(const SystemSettings&)> settings;  // Null until it was asked for.
  bool fail_create = false;
  bool lose_connection = false;
  int runs = 0;
  int quits = 0;

 private:
  std::expected<std::unique_ptr<PlatformWindow>, Error> Create(const PlatformWindowOptions& options,
                                                               WindowDelegate* delegate,
                                                               std::string name) {
    if (fail_create) {
      return std::unexpected(Error{"no window"});
    }
    windows_.push_back(options);
    delegates_.push_back(delegate);
    auto window =
      std::make_unique<FakePlatformWindow>(&commits_, &cursors_, events_, std::move(name));
    made_.push_back(window.get());
    return window;
  }

  EventLog* events_;
  std::vector<PlatformWindowOptions> windows_;
  std::vector<WindowDelegate*> delegates_;
  std::vector<PlatformWindow*> made_;
  bool quit_ = false;
  int commits_ = 0;
  std::vector<CursorShape> cursors_;
  std::mutex mutex_;
  std::condition_variable posted_;
  std::deque<std::move_only_function<void()>> tasks_;
};

// Written by the render thread, read by the test after `Finish`.
struct DrawLog {
  std::vector<PixelSize> sizes;
  std::vector<Color> backgrounds;
  std::vector<Color> fills;  // Of the first rectangle of each frame that starts with one.
  std::vector<std::thread::id> threads;
  std::vector<size_t> glyphs;  // How many each frame has.
  bool fail = false;
  std::vector<Error> warnings;  // Of the next frame. Set before it is submitted.
  EventLog events;
  std::atomic<int> releases = 0;  // Calls of `ReleaseUnused`, on the render thread.
  // Set by a test once widgets are gone, and whether `ReleaseUnused` was called after that.
  std::atomic<bool> widgets_gone = false;
  std::atomic<bool> released_after_widgets = false;
};

class FakeTarget final : public RenderTarget {
 public:
  explicit FakeTarget(DrawLog* log) : log_(log) {}
  FakeTarget(const FakeTarget&) = delete;
  FakeTarget& operator=(const FakeTarget&) = delete;
  ~FakeTarget() override { log_->events.Add("target"); }

  std::expected<void, Error> Draw(const Frame& frame,
                                  std::move_only_function<void()> before_present) override {
    log_->threads.push_back(std::this_thread::get_id());
    if (log_->fail) {
      return std::unexpected(Error{"draw failed"});
    }
    log_->sizes.push_back(frame.pixel_size);
    log_->backgrounds.push_back(frame.background);
    size_t glyphs = 0;
    for (const auto& item : frame.items) {
      if (const auto* run = std::get_if<GlyphRun>(&item)) {
        glyphs += run->glyphs.size();
      }
    }
    log_->glyphs.push_back(glyphs);
    if (!frame.items.empty()) {
      if (const auto* rect = std::get_if<RoundedRect>(&frame.items.front())) {
        log_->fills.push_back(rect->fill);
      }
    }
    before_present();
    return {};
  }

 private:
  DrawLog* log_;
};

class FakeRenderer final : public Renderer {
 public:
  FakeRenderer(DrawLog* log, bool creates_targets) : log_(log), creates_targets_(creates_targets) {}

  std::expected<std::unique_ptr<RenderTarget>, Error> CreateTarget(
    const NativeSurface& /*surface*/) override {
    if (!creates_targets_) {
      return std::unexpected(Error{"no surface"});
    }
    return std::make_unique<FakeTarget>(log_);
  }
  std::expected<Snapshot, Error> DrawToImage(const Frame& /*frame*/) override { return Snapshot{}; }
  std::vector<Error> TakeWarnings() override { return std::exchange(log_->warnings, {}); }
  void ReleaseUnused() override {
    ++log_->releases;  // First, as a test reads it once the flag is set.
    if (log_->widgets_gone) {
      log_->released_after_widgets = true;
    }
  }
  AtlasStats atlas_stats() const override { return {}; }
  TextureStats texture_stats() const override { return {}; }

 private:
  DrawLog* log_;
  bool creates_targets_;
};

// Waits for the render thread to run everything submitted so far.
inline void Finish(RenderThread& render_thread) {
  std::mutex mutex;
  std::condition_variable changed;
  bool finished = false;
  render_thread.RemoveTarget(render_thread.AddTarget({}, [](const Error&) {}), [&] {
    const std::scoped_lock lock(mutex);
    finished = true;
    changed.notify_one();
  });
  std::unique_lock lock(mutex);
  changed.wait(lock, [&finished] { return finished; });
}

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_FAKES_HPP_
