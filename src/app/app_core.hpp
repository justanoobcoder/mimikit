#ifndef MIMIKIT_APP_APP_CORE_HPP_
#define MIMIKIT_APP_APP_CORE_HPP_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

#include "app/render_thread.hpp"
#include "app/window.hpp"
#include "app/worker_pool.hpp"
#include "core/input.hpp"
#include "core/text_input.hpp"
#include "core/window_frame.hpp"
#include "mimikit/app.hpp"
#include "mimikit/element.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "platform/platform.hpp"
#include "text/font_provider.hpp"
#include "text/shaper.hpp"
#include "ui/root.hpp"
#include "ui/root_host.hpp"
#include "ui/theme.hpp"

namespace mimikit {

// What an App does, over a platform, a render thread and fonts that it is given, so that tests can
// give it fakes. UI thread only, except Post. The public functions are those of App, and Spawn
// takes the job that App::Spawn makes.
class AppCore {
 public:
  AppCore(std::unique_ptr<Platform> platform, std::unique_ptr<RenderThread> render_thread,
          std::unique_ptr<FontProvider> fonts, AppOptions options,
          size_t worker_threads = WorkerPool::kMaxThreads);
  AppCore(const AppCore&) = delete;
  AppCore& operator=(const AppCore&) = delete;
  ~AppCore();

  void OpenWindow(WindowOptions options, const std::function<Element()>& build);
  Computed<bool> dark() const { return dark_; }
  Computed<bool> reduced_motion() const {
    return Computed<bool>([chosen = reduced_motion_] { return chosen.get(); });
  }
  void SetClipboard(std::string text);
  int Run();
  void Quit();
  void Post(std::move_only_function<void()> task);
  Timer PostAfter(std::chrono::milliseconds delay, std::move_only_function<void()> task);
  void ShowFileDialog(const FileDialogOptions& options, FileDialogDone done);
  void OpenUrl(const std::string& url, OpenUrlDone done);
  void OpenPath(const std::string& path, OpenUrlDone done);
  // For a WindowHandle, both of a window that is in the list.
  void ActivateWindow(uint64_t id, std::string token);
  void ClearFocus(uint64_t id);
  void Spawn(std::unique_ptr<detail::Job> job) { workers_.Queue(std::move(job)); }
  // Without worker threads: see WorkerPool::RunNext.
  bool RunNextJob() { return workers_.RunNext(); }

 private:
  // What the Root of the window with this id asks of the app.
  class WindowHost final : public RootHost {
   public:
    // `app` must outlive the host.
    WindowHost(AppCore& app, uint64_t id) : app_(app), id_(id) {}

    void Invalidate() override;
    std::chrono::steady_clock::time_point Now() const override { return app_.platform_->Now(); }
    void InvalidateAt(std::chrono::steady_clock::time_point when) override;
    void SetCursor(CursorShape shape) override;
    void SetTextInput(TextInputClient* client) override;
    void TextInputChanged(TextChangeCause cause) override;
    void AccessibleChanged() override;
    void SetClipboard(ClipboardKind kind, std::string text) override;
    void RequestPaste(ClipboardKind kind) override;
    void OpenPopup(const Rect& anchor, Size size, Element content) override;
    bool MovePopup(const Rect& anchor) override;
    void ClosePopup() override;
    void StartMove() override;
    void StartResize(WindowEdge edge) override;
    void MinimizeWindow() override;
    void ToggleMaximized() override;
    void ShowWindowMenu(Point position) override;
    void CloseWindow() override { app_.AskToClose(id_); }
    void RunJob(std::unique_ptr<detail::Job> job) override { app_.Spawn(std::move(job)); }
    void Post(std::move_only_function<void()> task) override { app_.PostNotice(std::move(task)); }
    void OnError(const Error& error) override;

   private:
    // The window, or null while it is not in the list, as after it was closed.
    Window* window() const;

    AppCore& app_;
    const uint64_t id_;
  };

  struct AppWindow {
    std::unique_ptr<WindowHost> host;
    std::unique_ptr<Root> root;        // Destroyed before the host, which it uses.
    std::unique_ptr<Window> window;    // Destroyed first: its callbacks use the root.
    bool closing = false;              // A task that closes it is waiting.
    std::function<bool()> on_close{};  // See WindowOptions.
    // Gives the window and its Root the title. Empty if that never changes. Destroyed before them.
    std::optional<Effect> title_effect{};
    // Asks for what WindowOptions::fullscreen says. None for a popup. Destroyed likewise.
    std::optional<Effect> fullscreen_effect{};
    // The same for WindowOptions::maximized.
    std::optional<Effect> maximized_effect{};
    // Of WindowOptions, with the effect that follows it. None for a popup.
    std::optional<Signal<bool>> open{};
    std::optional<Effect> open_effect{};
    WindowHandle handle{};  // Of WindowOptions. Of nobody else for a popup.
  };

  // Returns the window that `handle` names, or null while that is not open.
  const AppWindow* Find(const std::optional<WindowHandle>& handle) const;
  // Opens a popup of the window with this id.
  void OpenPopup(uint64_t parent, const PopupOptions& options, Element content);
  // Returns the popup of the window with this id, or null.
  AppWindow* PopupOf(uint64_t id);
  // What the popup with this id asks of the app.
  WindowCallbacks PopupCallbacksFor(uint64_t id);
  // What the window with this id asks of the app: where its events are wired to its Root.
  WindowCallbacks CallbacksFor(uint64_t id);
  // Tells the Root of the window with this id whether that has the keyboard focus.
  void ChangeFocus(uint64_t id, bool focused);
  // The user wants the window with this id closed, which the app may refuse.
  void AskToClose(uint64_t id);
  // Posts what a widget tells the app.
  void PostNotice(std::move_only_function<void()> task);
  // The app quits: ends what is held in the windows, and tells it all that the widgets have for it,
  // or it would never hear that a button is let go of.
  void EndHolds();
  // Closes the window in a task of its own, because a window must not be destroyed from inside its
  // callbacks.
  void CloseSoon(uint64_t id);
  // Gives the windows the zoom of now, and closes a popup that has another one.
  void ApplyZoom();
  void Close(uint64_t id);
  void Report(const Error& error);
  // Calls `done` in a Batch, or without one has on_warning told of an error.
  OpenUrlDone Telling(OpenUrlDone done);

  AppOptions options_;
  Signal<bool> system_dark_{false};     // What the platform last said.
  Signal<bool> reduced_motion_{false};  // Likewise.
  Computed<bool> dark_;
  Computed<Themes> themes_;  // Of all windows.
  Computed<float> zoom_;     // Likewise.
  bool failed_ = false;
  bool running_ = false;             // In the platform's Run.
  bool quit_ = false;                // Quit was called since the last Run returned.
  bool last_window_closed_ = false;  // Since the platform's Run was entered.
  uint64_t last_window_id_ = 0;
  // The window, not a popup, that last got the keyboard focus or a press. 0 for none.
  uint64_t used_ = 0;
  // Of the one popup there can be, which is in `windows_` too, and of its window. 0 without one.
  uint64_t popup_ = 0;
  uint64_t popup_parent_ = 0;
  // Until a closed popup is gone from the window system, which allows no other one before.
  bool popup_exists_ = false;
  // Destroyed bottom up: the platform outlives the render thread, which outlives every Window, and
  // the workers, which post to it. The fonts outlive the shaper, which outlives every Root. A
  // WindowHost outlives its Root.
  std::unique_ptr<Platform> platform_;
  WorkerPool workers_;
  std::unique_ptr<FontProvider> fonts_;
  Shaper shaper_;
  std::unique_ptr<RenderThread> render_thread_;
  std::unordered_map<uint64_t, AppWindow> windows_;
  // What the widgets tell the app next, of which each has a posted task.
  std::deque<std::move_only_function<void()>> notices_;
  // Gives the windows their theme and the choice of motion. Last, so that it stops before they are
  // destroyed.
  std::optional<Effect> theme_effect_;
  std::optional<Effect> zoom_effect_;
};

}  // namespace mimikit

#endif  // MIMIKIT_APP_APP_CORE_HPP_
