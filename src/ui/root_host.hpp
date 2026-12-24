#ifndef MIMIKIT_UI_ROOT_HOST_HPP_
#define MIMIKIT_UI_ROOT_HOST_HPP_

#include <chrono>
#include <functional>
#include <memory>
#include <string>

#include "core/input.hpp"
#include "core/text_input.hpp"
#include "core/window_frame.hpp"
#include "mimikit/app.hpp"
#include "mimikit/element.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"

namespace mimikit {

// What a Root asks of whoever shows it. UI thread only.
class RootHost {
 public:
  RootHost() = default;
  RootHost(const RootHost&) = delete;
  RootHost& operator=(const RootHost&) = delete;
  virtual ~RootHost() = default;

  // The content no longer matches the last Paint. Called once until the next one; it must not paint
  // right away, as it may run in the middle of a change. The first Paint is not asked for.
  virtual void Invalidate() = 0;

  // The time that animations and delays go by.
  virtual std::chrono::steady_clock::time_point Now() const = 0;
  // Has Root::Invalidate called at `when`, or soon after. Cannot be undone.
  virtual void InvalidateAt(std::chrono::steady_clock::time_point when) = 0;

  // The pointer is to have this shape over the window from now on. Called only when it changes; it
  // is kDefault until then. Without a pointer in the window it is kDefault.
  virtual void SetCursor(CursorShape shape) = 0;

  // The text field with the focus is now `client`, or there is none if it is null, which it also is
  // while a popup is open. The one before must not be used any more. Called only when it changes;
  // it is null until then.
  virtual void SetTextInput(TextInputClient* client) = 0;
  // The text, selection or cursor of that field may have changed. It can change again before the
  // event or task ends.
  virtual void TextInputChanged(TextChangeCause cause) = 0;

  // What assistive technology reads may have changed, though the window looks the same. A Paint
  // changes it too, without this.
  virtual void AccessibleChanged() = 0;

  virtual void SetClipboard(ClipboardKind kind, std::string text) = 0;
  // Asks for the text of the clipboard, which comes later through Root::OnPaste, or never.
  virtual void RequestPaste(ClipboardKind kind) = 0;

  // Shows `content` in a popup of `size` next to `anchor`, a part of this window; see PopupOptions.
  // While it is open, it gets the keys of this window, and a press elsewhere closes it, which
  // does nothing else in this window; the wheel still works. Root::OnPopupClosed follows once it is
  // closed, or cannot be opened. Must be asked for in response to input, and there must be no other
  // popup of this window.
  virtual void OpenPopup(const Rect& anchor, Size size, Element content) = 0;
  // Puts the open popup next to `anchor` instead. Returns false if it cannot be moved. Also called
  // during Paint.
  virtual bool MovePopup(const Rect& anchor) = 0;
  // Closes it soon, which Root::OnPopupClosed follows too.
  virtual void ClosePopup() = 0;

  // What the title bar and the edges of a window that has one do; see PlatformWindow. A Root asks
  // for StartMove, StartResize and ShowWindowMenu only during a press of a button.
  virtual void StartMove() = 0;
  virtual void StartResize(WindowEdge edge) = 0;
  virtual void MinimizeWindow() = 0;
  // Maximizes the window, or restores it if it is maximized.
  virtual void ToggleMaximized() = 0;
  virtual void ShowWindowMenu(Point position) = 0;
  // Closes the window soon: not within the call.
  virtual void CloseWindow() = 0;

  // Runs `job` on a worker, and its Finish back on the UI thread, in a Batch.
  virtual void RunJob(std::unique_ptr<detail::Job> job) = 0;

  // Runs `task` on the UI thread soon, in a Batch, but not right away: it is for code of the app
  // that a Paint must not run into. It may run after the Root is gone.
  virtual void Post(std::move_only_function<void()> task) = 0;

  // The first thing that goes wrong in a widget, told during Paint.
  virtual void OnError(const Error& error) = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_ROOT_HOST_HPP_
