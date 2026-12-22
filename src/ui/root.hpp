#ifndef MIMIKIT_UI_ROOT_HPP_
#define MIMIKIT_UI_ROOT_HPP_

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "core/input.hpp"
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

  // Input of the window, after which `on_invalidate` may have been called. Each runs in a Batch, so
  // that effects run once the widgets have handled it.

  void OnPointer(const PointerEvent& event);
  // Goes to the widget under the pointer, and up until one uses it.
  void OnScroll(const ScrollEvent& event);
  // Tab and Shift+Tab move the focus; other keys go to the focused widget.
  void OnKey(const KeyEvent& event);
  // Whether the window has the keyboard focus; it does not until this says so.
  void OnFocusChange(bool focused);

  // Lays the content out in a window of `size`, if something changed, and adds it to `frame`, which
  // must have its scale.
  void Paint(Size size, Frame& frame);
  // For the widgets: the content no longer matches the last Paint.
  void Invalidate();
  // For the widgets: ends a press on `top` or below, and clears the focus if it is there.
  void DropInput(const Widget& top);
  // For the widgets: `top` and all below it are about to leave the tree.
  void Detach(const Widget& top);

 private:
  // Where in the tree order a widget was that lost the focus. Ids, as it and the widgets around it
  // may be destroyed.
  struct Place {
    uint64_t id = 0;
    std::vector<uint64_t> before{};  // All that came before it in the tree, sorted.
  };

  // Finds the widget under the pointer again.
  void UpdateHover();
  void SetHover(Widget* widget);
  void SetFocus(Widget* widget, bool ring);
  // Takes the focus from the focused widget, which must be one, because it cannot keep it, and
  // remembers where it was.
  void LoseFocus();
  // Focuses the next widget in tree order, or the one before, shows the ring, and has the next
  // Paint scroll to it. Without a focus, goes on from where it was lost, or starts at an end.
  void MoveFocus(bool backwards);
  void CancelPress();

  Shaper& shaper_;
  std::function<void()> on_invalidate_;
  std::function<void(const Error&)> on_error_;
  bool invalid_ = true;  // Until the first Paint.
  bool error_reported_ = false;
  std::optional<Point> pointer_;  // While it is in the window.
  Widget* hovered_ = nullptr;
  Widget* pressed_ = nullptr;  // Gets all pointer events until the primary button is released.
  Widget* focused_ = nullptr;
  std::optional<Place> lost_;  // Only while there is no focus because it was lost.
  bool ring_ = false;          // The focus was last moved with the keyboard.
  bool reveal_focus_ = false;  // The next Paint scrolls to the focused widget.
  bool window_focused_ = false;
  // Destroyed first, so that no widget outlives what it may call.
  std::unique_ptr<Widget> content_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_ROOT_HPP_
