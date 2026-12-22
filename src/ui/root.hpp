#ifndef MIMIKIT_UI_ROOT_HPP_
#define MIMIKIT_UI_ROOT_HPP_

#include <functional>
#include <memory>

#include "mimikit/element.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "scene/frame.hpp"
#include "text/shaper.hpp"
#include "ui/widget.hpp"

namespace mimikit {

// The widgets of one window. UI thread only.
class Root {
 public:
  // `shaper` must outlive the root. `on_invalidate` is called when the content no longer matches
  // the last Paint, once until the next one; it must not paint right away, as it may run in the
  // middle of a change. The first Paint is not asked for. `on_error` is told the first thing that
  // goes wrong in a widget, during Paint.
  Root(Shaper& shaper, Element content, std::function<void()> on_invalidate,
       std::function<void(const Error&)> on_error);
  Root(const Root&) = delete;
  Root& operator=(const Root&) = delete;
  ~Root() = default;

  // Lays the content out in a window of `size`, if something changed, and adds it to `frame`, which
  // must have its scale.
  void Paint(Size size, Frame& frame);
  // For the widgets: the content no longer matches the last Paint.
  void Invalidate();

 private:
  Shaper& shaper_;
  std::function<void()> on_invalidate_;
  std::function<void(const Error&)> on_error_;
  bool invalid_ = true;  // Until the first Paint.
  bool error_reported_ = false;
  // Destroyed first, so that no widget outlives what it may call.
  std::unique_ptr<Widget> content_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_ROOT_HPP_
