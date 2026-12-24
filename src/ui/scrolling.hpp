#ifndef MIMIKIT_UI_SCROLLING_HPP_
#define MIMIKIT_UI_SCROLLING_HPP_

// What Scroll, ListView and TextArea share.

#include <chrono>
#include <optional>

#include "core/input.hpp"
#include "mimikit/color.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/painter.hpp"
#include "ui/transition.hpp"
#include "ui/widget.hpp"

namespace mimikit {

// A view that could scroll by no more than this is at its end: the steps of a glide do not add up
// exactly.
inline constexpr float kLeastScroll = 0.01F;

// Whether Tab stops at `widget` or at anything below it.
bool HasTabStop(const Widget& widget);

// Returns how far to scroll a view of `height`, whose content is shown from `top` on, so that it
// shows `area` of the content, or as much of it as fits. 0 if it already does.
float RevealDistance(const Rect& area, float top, float height);

// Returns where `area` of the content is shown in `bounds`, cut off at the top and bottom, when the
// content is shown moved up by `offset`.
Rect PartInView(const Rect& area, const Rect& bounds, float offset);

// Returns how far `key` scrolls a view of `height`, or nothing if it is no arrow or page key.
std::optional<float> KeyDistance(Key key, float height);

// For a drag that scrolls a view in each frame: returns the seconds since the frame at `last`, and
// sets that to `now`. 0 for the first frame, which has none, and never so much that the view jumps
// after a pause.
float DragStep(std::optional<std::chrono::steady_clock::time_point>& last,
               std::chrono::steady_clock::time_point now);

// Returns how far `pointer`, which drags a selection, is past the end of a view at `edge`, both
// along one axis and growing outwards: more than 0 outside. Where the window that ends at
// `window_edge` is at the edge of the screen, the pointer cannot leave it, so the last pixel of the
// window counts as well past a view that ends there too.
float PastEdge(float pointer, float edge, float window_edge);

// Returns how fast a selection that is dragged `past` pixels beyond the edge of a view scrolls it,
// in pixels per second: faster the further.
float PastEdgeSpeed(float past);

// Draws the ring of the keyboard focus inside the edges of `bounds`.
void PaintFocusRing(Painter& painter, const Rect& bounds);

// The position indicator at the right edge of a Scroll, a ListView or a TextArea, or at the bottom
// edge for scrolling to the side. While the content does not fit, it takes the pointer on a strip
// there, wider than itself: the indicator can be dragged, and a press beside it on the strip
// scrolls a page towards the pointer. It only turns events into what the view is to do; where the
// content is stays the view's business.
class Scrollbar {
 public:
  // What a pointer event asks of the view.
  struct Request {
    std::optional<float> grabbed{};  // A drag starts, with the indicator this far along, 0 to 1.
    std::optional<float> way{};      // The drag moved it here: scroll that part of the way.
    float scroll = 0;                // Scroll by this.
  };

  // `view` is the widget that has the scrollbar, whose bounds it is in.
  Scrollbar(Widget& view, ScrollOptions options, Axis axis = Axis::kVertical);

  ScrollbarMode mode() const { return mode_; }
  // Whether `point`, in the coordinates of bounds() of the view, is on the strip. Not if the
  // content fit when it was last painted.
  bool Contains(Point point) const;
  // Whether the primary button went down on the strip and is still down.
  bool held() const { return held_; }
  // Handles a pointer event of the view. Returns nothing if it is not for the scrollbar, and then
  // for what the view shows.
  std::optional<Request> OnPointer(const PointerEvent& event);
  // The pointer left the view or came over it.
  void OnHover(bool hovered);
  // See Widget::OnUseChange.
  void OnUseChange();
  // The view has moved over the content, and is about to be painted.
  void OnMove() { moved_ = true; }
  // Leaves room at the end of the strip for another one that crosses it there, or not. From the
  // next Paint on.
  void set_crossed(bool crossed) { crossed_ = crossed; }
  // Draws the indicator for content that is `length` high, or wide, and scrolled by `offset`. Draws
  // nothing if the content fits. During a drag the indicator stays where it was dragged. With
  // `edge` it gets a thin edge in the color of the background, to show on a fill in the accent
  // color too.
  void Paint(Painter& painter, float length, float offset, bool edge = false);

 private:
  struct Drag {
    float at = 0;   // Where the pointer was along the axis when it started.
    float way = 0;  // Of the indicator then.
  };

  void SetMode(ScrollbarMode mode);
  // The part of a point, and where the bounds of the view start and how long they are, along the
  // axis.
  float AlongAxis(Point point) const { return axis_ == Axis::kVertical ? point.y : point.x; }
  float Start() const;
  float Extent() const;
  // How long the way is that the indicator lies on.
  float Track() const;
  // How far the indicator can move.
  float Travel() const;
  float IndicatorStart() const;
  // Whether `at`, along the axis, is beside the indicator.
  bool OnIndicator(float at) const;
  void SetOver(bool over);
  // Returns how much of it is seen at `now` in the mode kAuto, 0 to 1. `moved` says whether the
  // view has moved since the last Paint. Has the view painted again when what is seen changes.
  float Fade(Transition::TimePoint now, bool moved);

  Widget& view_;
  const Axis axis_;
  bool crossed_ = false;  // See set_crossed.
  ScrollbarMode mode_ = ScrollbarMode::kAlways;
  std::optional<ThemedColor> color_;  // Instead of that of the theme.
  // Of the indicator, as painted or dragged.
  float way_ = 0;
  float length_ = 0;  // 0 if the content fits.
  bool over_ = false;
  bool held_ = false;  // See held().
  std::optional<Drag> drag_;
  bool moved_ = false;  // Since the last Paint.
  // Only for kAuto, as of the last Paint.
  bool in_use_ = false;
  std::optional<Transition::TimePoint> last_use_;  // Or move. None while there is nothing to show.
  Transition fade_{std::chrono::milliseconds(200)};
  Transition::TimePoint wake_{};  // Of the latest RequestPaintAt.
  // Last, so that they stop before what they use is destroyed.
  std::optional<Effect> mode_effect_;
  std::optional<Effect> color_effect_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_SCROLLING_HPP_
