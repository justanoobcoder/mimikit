#include "ui/divider.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

#include "ui/follow.hpp"
#include "ui/painter.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"

namespace mimikit {
namespace {

// How far beside the line the pointer takes hold of it: before it, at the left or above, and after
// it. Less before it, where the scrollbar of that part is.
constexpr float kReachBefore = 2;
constexpr float kReachAfter = 6;
// While it is used.
constexpr float kThickness = 3;
constexpr float kKeyStep = 10;

bool IsHorizontal(PanelSide side) { return side == PanelSide::kLeft || side == PanelSide::kRight; }

}  // namespace

Divider::Divider(PanelSide side, PanelResize options)
    : Widget(Role::kSeparator),
      horizontal_(IsHorizontal(side)),
      at_end_(side == PanelSide::kRight || side == PanelSide::kBottom),
      options_(std::move(options)) {
  name_.Start(*this, options_.accessible_name);
  Follow(size_effect_, Prop<float>(options_.size), [this](float /*size*/) { RequestLayout(); });
}

float Divider::Longest(float room) const {
  return std::max(std::min(options_.max.value_or(kUnbounded),
                           room - style::kSeparatorWidth - options_.min_content),
                  options_.min);
}

float Divider::Fit(float room) const {
  const float size = options_.size.Peek();
  const float length = std::isnan(size) ? options_.min : size;
  // The window may be too small even for the shortest panel.
  const float fitting = std::min(std::clamp(length, options_.min, Longest(room)),
                                 std::max(room - style::kSeparatorWidth, 0.0F));
  // An infinite one in an infinite room cannot be placed.
  return std::isfinite(fitting) ? fitting : options_.min;
}

float Divider::least() const { return least_panel() + options_.min_content; }

float Divider::least_panel() const { return options_.min + style::kSeparatorWidth; }

void Divider::Place(const Rect& area, float length, LayoutContext& context) {
  shown_ = true;
  room_ = horizontal_ ? area.width : area.height;
  length_ = length;
  Rect place = area;
  const float line = at_end_ ? room_ - length - style::kSeparatorWidth : length;
  (horizontal_ ? place.x : place.y) += line - kReachBefore;
  (horizontal_ ? place.width : place.height) = kReachBefore + style::kSeparatorWidth + kReachAfter;
  Measure({}, context);
  Arrange(place, context);
}

void Divider::Hide(LayoutContext& context) {
  shown_ = false;
  drag_.reset();
  Measure({}, context);
  Arrange({}, context);
}

CursorShape Divider::cursor(Point /*point*/) const {
  return horizontal_ ? CursorShape::kResizeHorizontal : CursorShape::kResizeVertical;
}

void Divider::OnPointer(const PointerEvent& event) {
  const bool primary = event.button == PointerButton::kPrimary;
  if (event.action == PointerAction::kPress && primary) {
    if (event.clicks == 2 && options_.initial) {
      options_.size.set(*options_.initial);
    } else {
      drag_ = {.from = Along(event.position), .length = length_};
    }
    RequestPaint();
  } else if (event.action == PointerAction::kLeave ||
             (event.action == PointerAction::kRelease && primary)) {
    drag_.reset();
    RequestPaint();
  } else if (event.action == PointerAction::kMove && drag_) {
    const float moved = Along(event.position) - drag_->from;
    Resize(drag_->length + (at_end_ ? -moved : moved));
  }
}

bool Divider::OnKey(const KeyEvent& event) {
  if (!event.pressed || HasCommandModifier(event.modifiers)) {
    return false;
  }
  const float forward = at_end_ ? -kKeyStep : kKeyStep;
  if (event.key == (horizontal_ ? Key::kRight : Key::kDown)) {
    Resize(length_ + forward);
  } else if (event.key == (horizontal_ ? Key::kLeft : Key::kUp)) {
    Resize(length_ - forward);
  } else if (event.key == Key::kHome) {
    Resize(options_.min);
  } else if (event.key == Key::kEnd) {
    Resize(Longest(room_));
  } else if (event.key == Key::kEnter && options_.initial) {
    options_.size.set(*options_.initial);
  } else {
    return false;
  }
  return true;
}

void Divider::Resize(float length) {
  length = std::clamp(length, options_.min, Longest(room_));
  // What the user chose stays while the window is only too small for it, or even for the shortest
  // panel.
  if (length != std::clamp(length_, options_.min, Longest(room_))) {
    length_ = length;  // Several events may come before the next layout.
    options_.size.set(length);
  }
}

void Divider::OnHover(bool hovered) {
  hovered_ = hovered;
  RequestPaint();
}

void Divider::OnFocusChange(bool focused, bool ring) {
  if (const bool shown = focused && ring; shown != ring_) {
    ring_ = shown;
    RequestPaint();
  }
}

void Divider::Describe(AccessibleNode& node) const {
  node.name = name_.text();
  if (shown_) {
    node.value = {.now = length_, .min = options_.min, .max = Longest(room_), .step = 0};
  }
}

bool Divider::OnAction(const AccessibleAction& action) {
  if (!shown_ || action.kind != AccessibleAction::Kind::kSetValue || std::isnan(action.value)) {
    return false;
  }
  Resize(static_cast<float>(action.value));
  return true;
}

void Divider::Paint(Painter& painter) {
  if (!shown_ || !(hovered_ || drag_ || ring_)) {
    return;
  }
  Rect line = bounds();
  (horizontal_ ? line.x : line.y) += kReachBefore + ((style::kSeparatorWidth - kThickness) / 2);
  (horizontal_ ? line.width : line.height) = kThickness;
  painter.DrawRect({.rect = line, .fill = painter.theme().ring});
}

}  // namespace mimikit
