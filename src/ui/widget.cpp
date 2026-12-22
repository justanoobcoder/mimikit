#include "ui/widget.hpp"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstddef>
#include <ranges>
#include <utility>

#include "ui/root.hpp"

namespace mimikit {
namespace {

// A layout measures a widget with few different constraints; older ones are from sizes of the
// window that are gone.
constexpr size_t kMaxMeasurements = 4;

constinit std::atomic<uint64_t> last_id = 0;

}  // namespace

Widget::Widget(Role role) : id_(++last_id), role_(role) {}

Size Widget::Measure(const Constraints& constraints, LayoutContext& context) {
  const auto known = std::ranges::find(measurements_, constraints, &Measurement::constraints);
  if (known != measurements_.end()) {
    return known->size;
  }
  const Size wanted = OnMeasure(constraints, context);
  const Size size{
    .width = std::clamp(wanted.width, constraints.min.width, constraints.max.width),
    .height = std::clamp(wanted.height, constraints.min.height, constraints.max.height)};
  if (measurements_.size() == kMaxMeasurements) {
    measurements_.erase(measurements_.begin());
  }
  measurements_.push_back({.constraints = constraints, .size = size});
  // What the widget keeps, such as wrapped lines, now fits these constraints and not bounds().
  needs_layout_ = true;
  return size;
}

void Widget::Arrange(const Rect& rect, LayoutContext& context) {
  if (!needs_layout_ && rect == bounds_) {
    return;
  }
  bounds_ = rect;
  needs_layout_ = false;
  OnArrange(context);
}

void Widget::Paint(Painter& painter) {
  for (const std::unique_ptr<Widget>& child : children_) {
    child->Paint(painter);
  }
}

Widget* Widget::HitTest(Point point) {
  for (const std::unique_ptr<Widget>& child : std::views::reverse(children_)) {
    if (Widget* hit = child->HitTest(point)) {
      return hit;
    }
  }
  return Contains(bounds_, point) ? this : nullptr;
}

void Widget::RequestLayout() {
  // Above a widget that is already waiting for a layout, all are waiting.
  for (Widget* widget = this;
       widget != nullptr && !(widget->needs_layout_ && widget->measurements_.empty());
       widget = widget->parent_) {
    widget->needs_layout_ = true;
    widget->measurements_.clear();
  }
  RequestPaint();
}

void Widget::RequestPaint() {
  if (Root* root = FindRoot()) {
    root->Invalidate();
  }
}

void Widget::Append(std::unique_ptr<Widget> child) {
  child->parent_ = this;
  children_.push_back(std::move(child));
  RequestLayout();
}

std::unique_ptr<Widget> Widget::Remove(const Widget& child) {
  const auto found = std::ranges::find(children_, &child, &std::unique_ptr<Widget>::get);
  // NOLINTNEXTLINE(misc-static-assert): a false positive, it is only known at run time.
  assert(found != children_.end());
  if (Root* root = FindRoot()) {
    root->Detach(child);
  }
  std::unique_ptr<Widget> removed = std::move(*found);
  children_.erase(found);
  removed->parent_ = nullptr;
  RequestLayout();
  return removed;
}

void Widget::DropInput() {
  if (Root* root = FindRoot()) {
    root->DropInput(*this);
  }
}

Root* Widget::FindRoot() const {
  const Widget* top = this;
  while (top->parent_ != nullptr) {
    top = top->parent_;
  }
  return top->root_;
}

}  // namespace mimikit
