#ifndef MIMIKIT_PLATFORM_PLATFORM_HPP_
#define MIMIKIT_PLATFORM_PLATFORM_HPP_

#include <chrono>
#include <cstddef>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/accessibility.hpp"
#include "core/input.hpp"
#include "core/text_input.hpp"
#include "core/window_frame.hpp"
#include "mimikit/app.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "platform/unique_fd.hpp"
#include "renderer/renderer.hpp"
#include "scene/frame.hpp"

namespace mimikit {

class PlatformWindow;

// How small a window can be, and whether it can be anything else.
struct WindowLimits {
  Size min_size{};  // Of the content. Asked of the platform, which need not keep to it. 0 for none.
  // `min_size`, which is then not 0, is also the largest size.
  bool fixed = false;
  // Of the title bar that the app draws where `WindowFrameState::title_bar` says so. There the
  // platform adds the height to the size of the content, and asks for no less than the whole bar.
  float title_bar_height = 0;
  float title_bar_min_width = 0;

  bool operator==(const WindowLimits&) const = default;
};

struct PlatformWindowOptions {
  std::string app_id{};
  std::string title{};
  Size size{};  // Of the content. Used when the platform lets the window choose.
  WindowLimits limits{};
  PlatformWindow* parent = nullptr;  // Kept above it. Only used while the window is made.
  bool fullscreen = false;           // As if `SetFullscreen` were called at once.
  bool maximized = false;            // As if `SetMaximized` were.
};

// A popup of a window: below `anchor` and starting at its left edge if there is room, otherwise
// above it, moved sideways or made less high. `PlatformWindow::Reposition` gives it another anchor.
struct PopupOptions {
  Rect anchor{};  // In the parent's window coordinates, and within it.
  Size size{};    // Wanted; `OnConfigure` tells what it is.
};

struct FileDialogOptions {
  bool save = false;              // For a new file, or one to replace, instead of one that exists.
  bool multiple = false;          // Lets the user choose several files that exist.
  bool choose_directory = false;  // One that exists, instead of a file.
  std::string title{};
  std::string name{};       // Suggested for a file to save.
  std::string directory{};  // Where to start; empty for wherever the system likes.
  std::vector<FileFilter> filters{};
  std::optional<size_t> filter{};  // The place of the one that is set at the start.
};

// Told how a file dialog ended, with the place in `filters` of the one that was set then, if the
// system said.
using FileDialogDone = std::move_only_function<void(FilesResult, std::optional<size_t> filter)>;

// Told whether a link or a file was handed over, or why not. No error if the user chose no app for
// it.
using OpenUrlDone = std::move_only_function<void(std::expected<void, Error>)>;

struct WindowMetrics {
  Size size{};  // Of the whole window, with the title bar that the app draws.
  PixelSize pixel_size{};
  float scale = 1;
  WindowFrameState frame{};

  bool operator==(const WindowMetrics&) const = default;
};

// Receives a window's events, on the UI thread.
class WindowDelegate {
 public:
  WindowDelegate() = default;
  WindowDelegate(const WindowDelegate&) = delete;
  WindowDelegate& operator=(const WindowDelegate&) = delete;
  virtual ~WindowDelegate() = default;

  // The window needs a new frame with these metrics. The first call means it may start drawing.
  // Also called when the metrics are unchanged but the platform waits for a frame.
  virtual void OnConfigure(const WindowMetrics& metrics) = 0;

  // The previous frame was shown, so drawing another one makes sense. Not called while the window
  // is hidden.
  virtual void OnFrameDone() = 0;

  virtual void OnCloseRequested() = 0;

  // Whether the window is fullscreen, which the window system decides: the answer to
  // `SetFullscreen`, or its own doing. Right before the `OnConfigure` with the size for it, if one
  // follows, and also when nothing changed. Never while a request waits for its answer, whatever
  // the metrics say meanwhile. Not for a popup.
  virtual void OnFullscreen(bool fullscreen) = 0;
  // The same for `SetMaximized`, and for `ToggleMaximized`. Not called with false while the window
  // is fullscreen, as window systems differ in whether it then still counts as maximized.
  virtual void OnMaximized(bool maximized) = 0;

  // Input, in the order it happened. Never before the first `OnConfigure`.
  virtual void OnPointer(const PointerEvent& event) = 0;
  virtual void OnScroll(const ScrollEvent& event) = 0;
  // Files of another app are dragged over the window, now at `position`, or no longer: null.
  // Returns whether they could be dropped there. The pointer has left meanwhile.
  virtual bool OnFilesOver(std::optional<Point> position) = 0;
  // They were dropped at `position`, some time ago. Follows after they are no longer over it.
  virtual void OnFilesDropped(Point position, const std::vector<std::string>& paths) = 0;
  // Only while the window has the keyboard focus.
  virtual void OnKey(const KeyEvent& event) = 0;
  // The window got or lost the keyboard focus. Keys held down at that moment send no release.
  virtual void OnFocusChange(bool focused) = 0;

  // Text input, in one order with the keys. Only while the window has a text input client.

  // An input method changes the text. The client is asked for the result after this returns.
  virtual void OnTextInput(const TextInputEdit& edit) = 0;
  // The input method went away. What was being composed becomes text.
  virtual void OnTextInputLost() = 0;
  // The answer to `RequestPaste`: valid UTF-8 is not guaranteed.
  virtual void OnPaste(const std::string& text) = 0;
};

// A top-level window or a popup. Belongs to the UI thread.
class PlatformWindow {
 public:
  PlatformWindow() = default;
  PlatformWindow(const PlatformWindow&) = delete;
  PlatformWindow& operator=(const PlatformWindow&) = delete;
  virtual ~PlatformWindow() = default;

  virtual NativeSurface native_surface() const = 0;

  // Stops calling the delegate, which may then be destroyed before the window, the text input
  // client and the accessible source.
  virtual void DetachDelegate() = 0;

  // Replaces the title the window was made with. Needs no frame. Not for a popup.
  virtual void SetTitle(std::string title) = 0;

  // Replaces the limits the window was made with, except for `fixed`, which must be the same. A
  // window that is then too small grows, and a fixed one gets its new size, unless the window
  // system says how large it is; `OnConfigure` follows if its metrics change, maybe before this
  // returns. Not for a popup.
  virtual void SetLimits(const WindowLimits& limits) = 0;

  // The shape of the pointer over this window, now if it is there and every time it comes back.
  // kDefault until told. kHidden does nothing where the platform could not show it again.
  virtual void SetCursor(CursorShape shape) = 0;

  // What the parts of a title bar that the app draws do. All do nothing for a popup.

  // Let the user move or resize the window with the pointer. Only in response to a press of a
  // button, whose release may then never come.
  virtual void StartMove() = 0;
  virtual void StartResize(WindowEdge edge) = 0;
  virtual void Minimize() = 0;
  // Maximizes the window, or restores it if it is maximized.
  virtual void ToggleMaximized() = 0;
  // Asks for the whole screen, or for the former size. `OnFullscreen` follows with what came of the
  // latest request, never before this returns. Not for a popup.
  virtual void SetFullscreen(bool fullscreen) = 0;
  // The same for a maximized window and `OnMaximized`.
  virtual void SetMaximized(bool maximized) = 0;
  // Brings the window to the front and gives it the focus, if the window system agrees; else it may
  // only mark the window as wanting attention. `token` comes from the program that the user used
  // for it. Without one, the latest input of this app counts. Not for a popup.
  virtual void Activate(std::string token) = 0;
  // Shows the window menu of the window system at `position`, in window coordinates. Only in
  // response to a press of a button.
  virtual void ShowMenu(Point position) = 0;

  // For a popup: moves it next to `anchor`, in the parent's window coordinates, as if it had been
  // opened there, with the size asked for then. `OnConfigure` follows, also if no metrics change.
  // Returns false, and does nothing, if the window system cannot: it may not be able to move
  // popups, or has closed this one.
  virtual bool Reposition(const Rect& anchor) = 0;

  // The text field that has the focus in this window, or null for none. Used until it is replaced.
  // Input methods are told at the end of the event or task that calls this.
  virtual void SetTextInput(TextInputClient* client) = 0;
  // The text, selection or cursor of the client may have changed; told likewise.
  virtual void TextInputChanged(TextChangeCause cause) = 0;

  // What assistive technology reads of this window, or null for nothing. Used until it is replaced
  // or `DetachDelegate` is called, and in later events only, never within a call to this window.
  virtual void SetAccessibleSource(AccessibleSource* source) = 0;
  // What the source tells may have changed. Costs nothing while nobody reads it.
  virtual void AccessibleChanged() = 0;

  // Puts `text` on the clipboard. Only works in response to input, where the window system says so.
  // Does nothing for a kind that the window system does not have.
  virtual void SetClipboard(ClipboardKind kind, std::string text) = 0;
  // Asks for the text on the clipboard. Never waits: `OnPaste` follows in a later event, or never
  // if there is no text, the owner does not answer, or this is called again first, for either kind.
  virtual void RequestPaste(ClipboardKind kind) = 0;

  // Only after the first `OnConfigure`. Captures the surface state that belongs to a frame drawn
  // for the metrics last sent to `OnConfigure`. The render thread runs the result right before it
  // presents that frame, in the order the frames were prepared; the window must still exist then.
  // `OnFrameDone` follows once the frame was shown.
  virtual std::move_only_function<void()> PrepareCommit() = 0;
};

// What the user chose for all apps.
struct SystemSettings {
  bool dark = false;            // Prefers dark colors.
  bool reduced_motion = false;  // Prefers that things jump rather than slide.

  bool operator==(const SystemSettings&) const = default;
};

// The connection to the window system and its event loop. Belongs to the UI thread, except `Post`.
// The first window that it makes is activated with the token that the app was started with.
class Platform {
 public:
  Platform() = default;
  Platform(const Platform&) = delete;
  Platform& operator=(const Platform&) = delete;
  virtual ~Platform() = default;

  // `delegate` must live until the window is destroyed or `DetachDelegate` was called. It is not
  // called before this returns.
  virtual std::expected<std::unique_ptr<PlatformWindow>, Error> CreateWindow(
    const PlatformWindowOptions& options, WindowDelegate* delegate) = 0;

  // Opens a popup, in response to a press of a key or a button in `parent`, which must outlive it;
  // of several, the last is destroyed first. It gets the keyboard focus. `OnCloseRequested` says
  // that the window system has closed it, as after a click into another app; a click into another
  // window of this one goes there instead. `delegate` is as for `CreateWindow`.
  virtual std::expected<std::unique_ptr<PlatformWindow>, Error> CreatePopup(
    PlatformWindow& parent, const PopupOptions& options, WindowDelegate* delegate) = 0;

  // Has `handler` told what the user prefers: soon, also if the system does not answer, and then
  // after every change. It is not called before this returns. Called at most once. So that no
  // window starts in the wrong colors, a first `OnConfigure` may wait for the first answer, but
  // only for a moment.
  virtual void WatchSettings(std::function<void(const SystemSettings&)> handler) = 0;

  // Shows the file dialog of the system, over `parent` if it is not null, which may be destroyed
  // meanwhile. Never waits: `done` is called in a later event, once. It is destroyed without that
  // with the platform, which also closes the dialog. Without `multiple` it gets at most one file.
  virtual void ShowFileDialog(PlatformWindow* parent, const FileDialogOptions& options,
                              FileDialogDone done) = 0;

  // Opens `url` in the app that the user has for it, such as a browser. `parent` and `done` are as
  // for `ShowFileDialog`.
  virtual void OpenUrl(PlatformWindow* parent, const std::string& url, OpenUrlDone done) = 0;

  // As `OpenUrl`, for a file that was opened to read it.
  virtual void OpenFile(PlatformWindow* parent, UniqueFd file, OpenUrlDone done) = 0;

  // What `NativeSurface::display` is for the windows. Usable from any thread, as long as the
  // platform lives.
  virtual void* native_display() const = 0;

  // Handles events until `Quit`. Fails if the connection to the window system is lost.
  virtual std::expected<void, Error> Run() = 0;

  virtual void Quit() = 0;

  // Runs `task` on the UI thread, in the order posted. Callable from any thread. Tasks still
  // waiting when the platform is destroyed are dropped.
  virtual void Post(std::move_only_function<void()> task) = 0;

  // The clock of `PostAt`, which everything on the UI thread goes by, so that a test can have its
  // own.
  virtual std::chrono::steady_clock::time_point Now() const {
    return std::chrono::steady_clock::now();
  }

  // Runs `task` on the UI thread once, at `when` or soon after. UI thread only. Cannot be undone,
  // so the task looks for what it needs by an id. Dropped like the tasks of `Post`.
  virtual void PostAt(std::chrono::steady_clock::time_point when,
                      std::move_only_function<void()> task) = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_PLATFORM_HPP_
