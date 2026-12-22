#ifndef MIMIKIT_UI_ROOT_HOST_HPP_
#define MIMIKIT_UI_ROOT_HOST_HPP_

#include "core/input.hpp"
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

  // The first thing that goes wrong in a widget, told during Paint.
  virtual void OnError(const Error& error) = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_ROOT_HOST_HPP_
