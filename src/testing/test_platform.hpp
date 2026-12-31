#ifndef MIMIKIT_TESTING_TEST_PLATFORM_HPP_
#define MIMIKIT_TESTING_TEST_PLATFORM_HPP_

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "core/accessibility.hpp"
#include "core/input.hpp"
#include "core/text_input.hpp"
#include "mimikit/app.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "platform/platform.hpp"

namespace mimikit::testing {

class TestPlatform;

// A window or a popup that is only in memory. The harness calls its delegate.
class TestSurface final : public PlatformWindow {
 public:
  // `parent` is 0 for a window. `platform` must outlive the surface.
  TestSurface(TestPlatform& platform, uint64_t id, uint64_t parent, std::string title, Size size,
              const WindowLimits& limits, WindowDelegate* delegate);
  TestSurface(const TestSurface&) = delete;
  TestSurface& operator=(const TestSurface&) = delete;
  ~TestSurface() override = default;

  uint64_t id() const { return id_; }
  uint64_t parent() const { return parent_; }
  const std::string& title() const { return title_; }
  Size size() const { return size_; }
  bool fullscreen() const { return fullscreen_; }
  bool maximized() const { return maximized_; }
  WindowDelegate& delegate() const { return *delegate_; }
  AccessibleSource* accessible() const { return accessible_; }
  TextInputClient* text_input() const { return text_input_; }

  // Tells the delegate the size and state of now.
  void Configure();
  void Resize(Size size);

  NativeSurface native_surface() const override { return {}; }
  void DetachDelegate() override;
  void SetTitle(std::string title) override { title_ = std::move(title); }
  void SetLimits(const WindowLimits& limits) override;
  void SetCursor(CursorShape /*shape*/) override {}
  void StartMove() override {}
  void StartResize(WindowEdge /*edge*/) override {}
  void Minimize() override {}
  void ToggleMaximized() override { SetMaximized(!maximized_); }
  // For the app, which always gets what it asks for, and for a test, as the window system.
  void SetFullscreen(bool fullscreen) override;
  void SetMaximized(bool maximized) override;
  void Activate(std::string token) override;
  void ShowMenu(Point /*position*/) override {}
  bool Reposition(const Rect& anchor) override;
  void SetTextInput(TextInputClient* client) override { text_input_ = client; }
  void TextInputChanged(TextChangeCause /*cause*/) override {}
  void SetAccessibleSource(AccessibleSource* source) override { accessible_ = source; }
  void AccessibleChanged() override {}
  void SetClipboard(ClipboardKind kind, std::string text) override;
  void RequestPaste(ClipboardKind kind) override;
  std::move_only_function<void()> PrepareCommit() override;

 private:
  friend class TestPlatform;

  // Returns the size that the limits make of `size`.
  Size Fit(Size size) const;
  bool fills_screen() const { return fullscreen_ || maximized_; }
  // Sets `state`, which is one of the two that fill the screen, and tells the delegate.
  void SetState(bool& state, bool value);

  TestPlatform& platform_;
  const uint64_t id_;
  const uint64_t parent_;
  std::string title_;
  Size size_;
  Size former_size_{};  // From before it filled the screen.
  bool fullscreen_ = false;
  bool maximized_ = false;
  WindowLimits limits_;
  WindowDelegate* delegate_;
  AccessibleSource* accessible_ = nullptr;
  TextInputClient* text_input_ = nullptr;
  bool configured_ = false;
  bool frame_waits_ = false;  // One was painted and not yet reported as shown.
  int frames_ = 0;            // Reported since StartFrames.
};

// A window system for tests: everything on it happens when the harness says so, on a clock that it
// moves. UI thread only, except Post.
class TestPlatform final : public Platform {
 public:
  using TimePoint = std::chrono::steady_clock::time_point;

  // Runs the tasks that wait, then those of PostAt that are due by now, as a turn of the real event
  // loop does, and so on with those that came meanwhile, but no more than `most`. Returns how many
  // it ran.
  size_t RunTasks(size_t most);
  bool HasTasks();
  // Returns once a task waits, or after `time`.
  void WaitForTask(std::chrono::milliseconds time);

  // Has each window go on to its next frame if it waits for that and had fewer than `most` since
  // StartFrames. Returns whether there was one.
  bool ShowFrames(int most);
  void StartFrames();
  bool FrameWaits() const;

  void set_now(TimePoint now) { now_ = now; }
  // When the next task of PostAt is due, if there is any.
  std::optional<TimePoint> NextTimer() const;

  // Returns the surface with this id, or null if it is closed.
  TestSurface* Find(uint64_t id) const;
  // Those that are open, in the order they were made.
  const std::vector<TestSurface*>& surfaces() const { return surfaces_; }
  // The open popup of the window with this id, or null.
  TestSurface* PopupOf(uint64_t id) const;

  // The window that the user works with, 0 for one of another app.
  uint64_t active() const { return active_; }
  void SetActive(uint64_t id);
  // What gets the keys: the active window, or its popup. Null without one.
  TestSurface* focused() const { return Find(focused_); }

  // Moves the mouse to `point` of `surface`.
  void MovePointer(TestSurface& surface, Point point, const KeyModifiers& modifiers);
  // Moves it out of all surfaces.
  void LeavePointer();
  // The surface that the mouse is over, or null, and where.
  TestSurface* under_pointer() const { return Find(under_pointer_); }
  Point pointer() const { return pointer_; }

  void SetSettings(const SystemSettings& settings);
  const SystemSettings& settings() const { return settings_; }

  struct WaitingDialog {
    FileDialogOptions options{};
    FileDialogDone done;
  };

  std::deque<WaitingDialog> file_dialogs;
  std::vector<std::string> opened;  // By OpenUrl and OpenFile.
  std::map<ClipboardKind, std::string> clipboards;

  std::expected<std::unique_ptr<PlatformWindow>, Error> CreateWindow(
    const PlatformWindowOptions& options, WindowDelegate* delegate) override;
  std::expected<std::unique_ptr<PlatformWindow>, Error> CreatePopup(
    PlatformWindow& parent, const PopupOptions& options, WindowDelegate* delegate) override;
  void WatchSettings(std::function<void(const SystemSettings&)> handler) override;
  void ShowFileDialog(PlatformWindow* parent, const FileDialogOptions& options,
                      FileDialogDone done) override;
  void OpenUrl(PlatformWindow* parent, const std::string& url, OpenUrlDone done) override;
  void OpenFile(PlatformWindow* parent, UniqueFd file, OpenUrlDone done) override;
  void* native_display() const override { return nullptr; }
  // The app should not call App::Run in a test. If it does, only the tasks run.
  std::expected<void, Error> Run() override;
  void Quit() override {}
  void Post(std::move_only_function<void()> task) override;
  TimePoint Now() const override { return now_; }
  void PostAt(TimePoint when, std::move_only_function<void()> task) override;

 private:
  friend class TestSurface;

  std::unique_ptr<PlatformWindow> Add(std::unique_ptr<TestSurface> surface);
  // The surface is closed.
  void Remove(const TestSurface& surface);
  // Gives the keyboard focus to what should have it, and takes it from what had it.
  void UpdateFocus();

  // Not that of the computer, so that no test can depend on it. Far from 0, as widgets subtract.
  TimePoint now_{std::chrono::hours(1000)};
  uint64_t last_id_ = 0;
  std::vector<TestSurface*> surfaces_;
  uint64_t active_ = 0;
  std::vector<uint64_t> used_;  // The open windows that were active, the latest last.
  uint64_t focused_ = 0;        // As the surfaces were told.
  uint64_t under_pointer_ = 0;
  Point pointer_{};  // In that surface.
  SystemSettings settings_;
  std::function<void(const SystemSettings&)> on_settings_;
  std::multimap<TimePoint, std::move_only_function<void()>> timers_;

  std::mutex mutex_;
  std::condition_variable posted_;
  std::deque<std::move_only_function<void()>> tasks_;  // Guarded by `mutex_`.
};

}  // namespace mimikit::testing

#endif  // MIMIKIT_TESTING_TEST_PLATFORM_HPP_
