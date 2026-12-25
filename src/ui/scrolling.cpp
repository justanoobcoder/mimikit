#include "ui/scrolling.hpp"

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <utility>

#include "ui/follow.hpp"
#include "ui/follow_color.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"

namespace mimikit {
namespace {

// How long an automatic scrollbar stays after its last use.
constexpr std::chrono::seconds kHideDelay{1};
// The longest time between two frames that a drag makes up for.
constexpr std::chrono::duration<float> kMaxDragStep{0.1F};
// See PastEdgeSpeed.
constexpr float kPastEdgeSpeed = 60;
constexpr float kPastEdgeSpeedPerPixel = 15;
constexpr float kMaxPastEdgeSpeed = 2000;
// See PastEdge.
constexpr float kPastWindowEdge = 16;

}  // namespace

bool HasTabStop(const Widget& widget) {
  return widget.tab_stop() ||
         std::ranges::any_of(widget.children(), [](const std::unique_ptr<Widget>& child) {
           return HasTabStop(*child);
         });
}

float RevealDistance(const Rect& area, float top, float height) {
  // How far the edges of the area are below those of the view. Both of one sign means that there is
  // something to gain, by the smaller of the two.
  const float above = area.y - top;
  const float below = above + area.height - height;
  if (above < 0 && below < 0) {
    return std::max(above, below);
  }
  if (above > 0 && below > 0) {
    return std::min(above, below);
  }
  return 0;
}

Rect PartInView(const Rect& area, const Rect& bounds, float offset) {
  const float shown = std::max(area.y - offset, bounds.y);
  const float end = std::min(area.y - offset + area.height, bounds.y + bounds.height);
  return {.x = area.x, .y = shown, .width = area.width, .height = std::max(end - shown, 0.0F)};
}

float DragStep(std::optional<std::chrono::steady_clock::time_point>& last,
               std::chrono::steady_clock::time_point now) {
  const std::chrono::duration<float> passed = now - last.value_or(now);
  last = now;
  return std::min(passed, kMaxDragStep).count();
}

std::optional<float> KeyDistance(Key key, float height) {
  // A page leaves a line of the last one in view.
  const float page = std::max(height - style::kScrollLine, style::kScrollLine);
  switch (key) {
    case Key::kUp:
      return -style::kScrollLine;
    case Key::kDown:
      return style::kScrollLine;
    case Key::kPageUp:
      return -page;
    case Key::kPageDown:
      return page;
    default:
      return std::nullopt;
  }
}

float PastEdge(float pointer, float edge, float window_edge) {
  const float past = pointer - edge;
  const bool at_window_edge = edge > window_edge - 1 && pointer > window_edge - 1;
  return at_window_edge ? std::max(past, kPastWindowEdge) : past;
}

float PastEdgeSpeed(float past) {
  return std::min(kPastEdgeSpeed + (past * kPastEdgeSpeedPerPixel), kMaxPastEdgeSpeed);
}

void PaintFocusRing(Painter& painter, const Rect& bounds) {
  painter.DrawRect(
    {.rect = bounds, .border_width = style::kRingWidth, .border_color = painter.theme().ring});
}

Scrollbar::Scrollbar(Widget& view, ScrollOptions options, Axis axis) : view_(view), axis_(axis) {
  Follow(mode_effect_, std::move(options.scrollbar), [this](ScrollbarMode mode) { SetMode(mode); });
  FollowColor(view_, color_effect_, std::move(options.scrollbar_color), color_);
}

void Scrollbar::SetMode(ScrollbarMode mode) {
  if (mode == mode_) {
    return;
  }
  mode_ = mode;
  last_use_.reset();
  if (mode == ScrollbarMode::kHidden) {
    length_ = 0;
    over_ = false;
    drag_.reset();
  }
  view_.RequestPaint();
}

bool Scrollbar::Contains(Point point) const {
  Rect strip = view_.bounds();
  const float room = crossed_ ? style::kScrollbarGrabWidth : 0;
  // At most half of a low view, so that what is in it can still be clicked.
  const float across = axis_ == Axis::kVertical ? strip.width : strip.height;
  const float width =
    OnIndicator(AlongAxis(point))
      ? std::clamp(across / 2, style::kScrollbarHitWidth, style::kScrollbarGrabWidth)
      : style::kScrollbarHitWidth;
  if (axis_ == Axis::kVertical) {
    strip.x += strip.width - width;
    strip.width = width;
    strip.height -= room;
  } else {
    strip.y += strip.height - width;
    strip.height = width;
    strip.width -= room;
  }
  return length_ > 0 && mimikit::Contains(strip, point);
}

float Scrollbar::IndicatorStart() const {
  return Start() + style::kScrollbarMargin + (Travel() * way_);
}

bool Scrollbar::OnIndicator(float at) const {
  const float start = IndicatorStart();
  return at >= start && at < start + length_;
}

float Scrollbar::Start() const {
  const Rect& bounds = view_.bounds();
  return axis_ == Axis::kVertical ? bounds.y : bounds.x;
}

float Scrollbar::Extent() const {
  const Rect& bounds = view_.bounds();
  return axis_ == Axis::kVertical ? bounds.height : bounds.width;
}

float Scrollbar::Track() const {
  const float room = crossed_ ? style::kScrollbarGrabWidth : 0;
  return std::max(Extent() - room - (2 * style::kScrollbarMargin), 0.0F);
}

std::optional<Scrollbar::Request> Scrollbar::OnPointer(const PointerEvent& event) {
  const bool primary = event.button == PointerButton::kPrimary;
  const bool release = event.action == PointerAction::kRelease && primary;
  const float at = AlongAxis(event.position);
  Request request;
  if (held_) {
    if (drag_ && (event.action == PointerAction::kMove || release) && Travel() > 0) {
      const float way = std::clamp(drag_->way + ((at - drag_->at) / Travel()), 0.0F, 1.0F);
      if (way != way_) {
        way_ = way;
        request.way = way;
        view_.RequestPaint();
      }
    }
    if (release || event.action == PointerAction::kLeave) {
      held_ = false;
      drag_.reset();
      SetOver(release && Contains(event.position));
      // The content may have changed under a drag.
      view_.RequestPaint();
    }
    return request;
  }
  const bool on_strip = event.action != PointerAction::kLeave && Contains(event.position);
  SetOver(on_strip);
  if (!on_strip) {
    return std::nullopt;
  }
  if (event.action == PointerAction::kPress && primary) {
    held_ = true;
    if (OnIndicator(at)) {
      drag_ = Drag{.at = at, .way = way_};
      request.grabbed = way_;
    } else {
      request.scroll =
        *KeyDistance(at < IndicatorStart() ? Key::kPageUp : Key::kPageDown, Extent());
    }
    view_.RequestPaint();
  }
  return request;
}

void Scrollbar::OnHover(bool hovered) {
  // Where the pointer is comes with the events.
  if (!hovered) {
    SetOver(false);
  }
}

void Scrollbar::Paint(Painter& painter, float length, float offset, bool edge) {
  if (mode_ == ScrollbarMode::kHidden) {
    return;
  }
  // What rounding left over is nothing to scroll.
  const float left = length - Extent();
  const float hidden = left > style::kFitTolerance ? left : 0;
  if (!drag_) {
    length_ = 0;
    if (hidden > 0) {
      const float track = Track();
      length_ = std::min(std::max(track * Extent() / length, style::kScrollbarMinLength), track);
      way_ = std::clamp(offset / hidden, 0.0F, 1.0F);
    }
  }
  const bool moved = std::exchange(moved_, false);
  if (hidden <= 0) {
    if (mode_ == ScrollbarMode::kAuto) {
      in_use_ = view_.IsInUse();
      last_use_.reset();
    }
    return;
  }
  Color fill = color_ ? ResolveMark(painter.theme(), *color_) : painter.theme().scrollbar;
  Color around = painter.theme().background;
  if (mode_ == ScrollbarMode::kAuto) {
    const float seen = Fade(painter.now(), moved);
    if (seen == 0) {
      length_ = 0;
      return;
    }
    fill.alpha *= seen;
    around.alpha *= seen;
  }
  const float width = over_ || drag_ ? style::kScrollbarActiveWidth : style::kScrollbarWidth;
  const Rect& bounds = view_.bounds();
  const float start = IndicatorStart();
  const bool vertical = axis_ == Axis::kVertical;
  const float beside = style::kScrollbarMargin + width;
  const Rect rect{.x = vertical ? bounds.x + bounds.width - beside : start,
                  .y = vertical ? start : bounds.y + bounds.height - beside,
                  .width = vertical ? width : length_,
                  .height = vertical ? length_ : width};
  if (edge) {
    painter.DrawRect({.rect = {.x = rect.x - 1,
                               .y = rect.y - 1,
                               .width = rect.width + 2,
                               .height = rect.height + 2},
                      .radius = (width / 2) + 1,
                      .fill = around});
  }
  painter.DrawRect({.rect = rect, .radius = width / 2, .fill = fill});
}

void Scrollbar::OnUseChange() {
  if (mode_ == ScrollbarMode::kAuto && view_.IsInUse() != in_use_) {
    view_.RequestPaint();
  }
}

float Scrollbar::Fade(Transition::TimePoint now, bool moved) {
  const bool in_use = view_.IsInUse();
  const bool first = !last_use_;
  // One that has just ended counts too.
  if (first || in_use || in_use_ || moved) {
    last_use_ = now;
  }
  in_use_ = in_use;
  const Transition::TimePoint due = *last_use_ + kHideDelay;
  const bool shown = in_use || now < due;
  if (first) {
    fade_.Jump(1);
  } else {
    fade_.MoveTo(shown ? 1 : 0, now);
  }
  if (fade_.IsMoving(now)) {
    view_.RequestPaint();
  } else if (!in_use && shown && now >= wake_) {
    // A timer cannot be taken back, so there is one at a time.
    wake_ = due;
    view_.RequestPaintAt(due);
  }
  return fade_.At(now);
}

float Scrollbar::Travel() const { return Track() - length_; }

void Scrollbar::SetOver(bool over) {
  if (over != over_) {
    over_ = over;
    view_.RequestPaint();
  }
}

}  // namespace mimikit
