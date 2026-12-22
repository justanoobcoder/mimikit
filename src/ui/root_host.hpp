#ifndef MIMIKIT_UI_ROOT_HOST_HPP_
#define MIMIKIT_UI_ROOT_HOST_HPP_

#include <string>

#include "core/input.hpp"
#include "core/text_input.hpp"
#include "mimikit/error.hpp"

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

  // The pointer is to have this shape over the window from now on. Called only when it changes; it
  // is kDefault until then. Without a pointer in the window it is kDefault.
  virtual void SetCursor(CursorShape shape) = 0;

  // The text field with the focus is now `client`, or there is none if it is null. The one before
  // must not be used any more. Called only when it changes; it is null until then.
  virtual void SetTextInput(TextInputClient* client) = 0;
  // The text, selection or cursor of that field may have changed. It can change again before the
  // event or task ends.
  virtual void TextInputChanged(TextChangeCause cause) = 0;

  virtual void SetClipboard(std::string text) = 0;
  // Asks for the text of the clipboard, which comes later through Root::OnPaste, or never.
  virtual void RequestPaste() = 0;

  // The first thing that goes wrong in a widget, told during Paint.
  virtual void OnError(const Error& error) = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_ROOT_HOST_HPP_
