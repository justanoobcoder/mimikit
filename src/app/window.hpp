#ifndef MIMIKIT_APP_WINDOW_HPP_
#define MIMIKIT_APP_WINDOW_HPP_

#include <chrono>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "app/render_thread.hpp"
#include "core/accessibility.hpp"
#include "core/input.hpp"
#include "core/text_input.hpp"
#include "core/window_frame.hpp"
#include "mimikit/app.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "platform/platform.hpp"
#include "scene/frame.hpp"

namespace mimikit {

// What a window asks of its owner. All run on the UI thread.
struct WindowCallbacks {
  // Fills in the background and content of a frame for a window with these metrics. The frame's
  // pixel size and scale are already set.
  std::function<void(const WindowMetrics&, Frame&)> paint;

  std::function<void()> on_close_requested;

  // The window system has said something new of the window. A frame follows once one can be drawn.
  std::function<void(const WindowMetrics&)> on_configure{};

  // The window system has made the window fullscreen or ended that, by itself or against what
  // SetFullscreen asked for.
  std::function<void(bool fullscreen)> on_fullscreen{};
  // The same for a maximized window and SetMaximized.
  std::function<void(bool maximized)> on_maximized{};

  // Input. Each may be empty.
  std::function<void(const PointerEvent&)> on_pointer{};
  std::function<void(const ScrollEvent&)> on_scroll{};
  std::function<bool(std::optional<Point>)> on_files_over{};
  std::function<void(Point, const std::vector<std::string>&)> on_files_dropped{};
  std::function<void(const KeyEvent&)> on_key{};
  std::function<void(bool focused)> on_focus_change{};
  std::function<void(const TextInputEdit&)> on_text_input{};
  std::function<void()> on_text_input_lost{};
  std::function<void(const std::string&)> on_paste{};

  // The window cannot be drawn any more.
  std::function<void(const Error&)> on_error;

  // Some time after the Window is destroyed: the window is gone from the screen. Not called if the
  // platform stops running first.
  std::function<void()> on_gone{};
};

// A window whose content is painted on the UI thread and drawn on the render thread. At most one
// frame is in flight: the next one is painted when the window system reports that the previous one
// was shown. A hidden window therefore draws nothing, and an unchanged one neither.
//
// A window has a zoom: how many logical pixels of the platform one of the widgets is. All that goes
// through this class is converted, so nothing else knows of it: the callbacks and the methods have
// the pixels of the widgets, and the scale of a frame is that of the platform times the zoom.
//
// Belongs to the UI thread. Must not be destroyed from inside its own callbacks: post a task that
// refers to its owner. The task must not own the window, because tasks may be dropped after the
// render thread is gone.
class Window final : public WindowDelegate {
 public:
  // How long the pointer rests before it is hidden, see HideIdlePointer.
  static constexpr std::chrono::seconds kIdleBeforeHiding{3};

  // `render_thread` must outlive the window, and `platform` must outlive `render_thread`. `zoom` is
  // as for SetZoom.
  static std::expected<std::unique_ptr<Window>, Error> Create(Platform& platform,
                                                              RenderThread& render_thread,
                                                              const PlatformWindowOptions& options,
                                                              float zoom,
                                                              WindowCallbacks callbacks);
  // The same for a popup of `parent`, which must be destroyed after it. It keeps the zoom that the
  // parent has now.
  static std::expected<std::unique_ptr<Window>, Error> CreatePopup(Platform& platform,
                                                                   RenderThread& render_thread,
                                                                   Window& parent,
                                                                   const PopupOptions& options,
                                                                   WindowCallbacks callbacks);

  // Does not wait for the GPU: the platform's window disappears once the render thread is done with
  // it.
  ~Window() override;

  // What the platform knows it as, for a window that belongs to it.
  PlatformWindow* platform_window() const { return platform_window_.get(); }

  // Asks for a new frame, because the content changed.
  void Invalidate();

  // Shows everything `zoom` times as large, at least 0, in the same window. It grows if it then is
  // smaller than its limits, and changes its size with the zoom if that is fixed. Not for a popup.
  // Paints at once, like Invalidate.
  void SetZoom(float zoom);
  float zoom() const { return zoom_; }

  // Not for a popup.
  void SetTitle(std::string title);

  // Asks for the whole screen or the former size, unless the window has that already or was last
  // asked for it. Not for a popup.
  void SetFullscreen(bool fullscreen);
  // The same for a maximized window.
  void SetMaximized(bool maximized);

  // Gives the pointer this shape over the window, once it is not hidden.
  void SetCursor(CursorShape shape);

  // From now on hides the pointer while it rests over the window and that is fullscreen.
  void HideIdlePointer();

  // For a popup: moves it next to `anchor`; see PlatformWindow::Reposition.
  bool Reposition(const Rect& anchor);

  // These go to the platform's window as they are, but for the zoom.
  void StartMove();
  void StartResize(WindowEdge edge);
  void Minimize();
  void ToggleMaximized();
  void Activate(std::string token);
  void ShowMenu(Point position);
  void SetTextInput(TextInputClient* client);
  void TextInputChanged(TextChangeCause cause);
  void SetAccessibleSource(AccessibleSource* source);
  void AccessibleChanged();
  void SetClipboard(ClipboardKind kind, std::string text);
  void RequestPaste(ClipboardKind kind);

  // Shows a file dialog over this window; see Platform::ShowFileDialog.
  void ShowFileDialog(const FileDialogOptions& options, FileDialogDone done);
  // Opens a link for this window; see Platform::OpenUrl.
  void OpenUrl(const std::string& url, OpenUrlDone done);
  // Likewise a file; see Platform::OpenFile.
  void OpenFile(UniqueFd file, OpenUrlDone done);

  void OnConfigure(const WindowMetrics& metrics) override;
  void OnFrameDone() override;
  void OnCloseRequested() override;
  void OnFullscreen(bool fullscreen) override;
  void OnMaximized(bool maximized) override;
  void OnPointer(const PointerEvent& event) override;
  void OnScroll(const ScrollEvent& event) override;
  bool OnFilesOver(std::optional<Point> position) override;
  void OnFilesDropped(Point position, const std::vector<std::string>& paths) override;
  void OnKey(const KeyEvent& event) override;
  void OnFocusChange(bool focused) override;
  void OnTextInput(const TextInputEdit& edit) override;
  void OnTextInputLost() override;
  void OnPaste(const std::string& text) override;

 private:
  Window(Platform& platform, RenderThread& render_thread, float zoom, WindowCallbacks callbacks);

  // Takes over the window that the platform made, or its error, and has the render thread draw it.
  std::expected<void, Error> Adopt(std::expected<std::unique_ptr<PlatformWindow>, Error> made);
  void DrawIfNeeded();

  // The pointer did something, or the window began or ended to be fullscreen: shows the pointer,
  // and hides it after a while if it is to be.
  void WakePointer();
  // Has the pointer hidden once it has rested for long enough.
  void WatchPointer();
  void SetPointerHidden(bool hidden);

  Platform& platform_;
  RenderThread& render_thread_;
  WindowCallbacks callbacks_;
  std::unique_ptr<PlatformWindow> platform_window_;
  RenderThread::TargetId target_ = 0;
  float zoom_;
  WindowLimits limits_{};    // In the pixels of the widgets.
  WindowMetrics metrics_;    // Likewise.
  bool fullscreen_ = false;  // As last asked for or told.
  bool maximized_ = false;   // Likewise.
  bool configured_ = false;
  bool dirty_ = false;
  bool frame_in_flight_ = false;

  bool hides_idle_pointer_ = false;
  std::optional<Point> pointer_;  // While it is over the window, in the pixels of the platform.
  std::chrono::steady_clock::time_point pointer_woke_;
  bool pointer_watched_ = false;  // A task of WatchPointer waits. There is one at most.
  bool pointer_hidden_ = false;
  CursorShape cursor_ = CursorShape::kDefault;  // Of the pointer when it is not hidden.

  // What the platform has of the text field and the content of this window. A new field gets a new
  // object, as the platform tells them apart by that.
  TextInputClient* text_input_ = nullptr;
  std::unique_ptr<TextInputClient> zoomed_text_input_;
  std::unique_ptr<AccessibleSource> zoomed_source_;

  // Lets a task that was posted, such as for an error of the render thread, notice that the window
  // is gone.
  std::shared_ptr<Window*> self_ = std::make_shared<Window*>(this);
};

}  // namespace mimikit

#endif  // MIMIKIT_APP_WINDOW_HPP_
