#include "ui/widget.hpp"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <ranges>
#include <utility>

#include "mimikit/signal.hpp"
#include "ui/root.hpp"
#include "ui/transition.hpp"

namespace mimikit {
namespace {

// A layout measures a widget with few different constraints; older ones are from sizes of the
// window that are gone.
constexpr size_t kMaxMeasurements = 4;

constinit std::atomic<uint64_t> last_id = 0;

}  // namespace

Widget::Widget(Role role) : id_(++last_id), role_(role) {}

void Widget::set_root(Root* root) {
  root_ = root;
  if (root != nullptr) {
    Attach(*root);
  }
}

void Widget::Attach(Root& root) {
  {
    const detail::UntrackedScope untracked;
    OnAttach(root);
  }
  for (const std::unique_ptr<Widget>& child : children_) {
    child->Attach(root);
  }
}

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
    // Not the one without limits, if the oldest: a Table asks for it at every width that it is
    // measured with, and tables in each other would find it anew each time.
    const bool keep = measurements_.front().constraints == Constraints{};
    measurements_.erase(measurements_.begin() + (keep ? 1 : 0));
  }
  measurements_.push_back({.constraints = constraints, .size = size});
  // What the widget keeps, such as wrapped lines, now fits these constraints and not bounds().
  needs_layout_ = true;
  return size;
}

float Widget::MinWidth(LayoutContext& context) {
  if (!min_width_) {
    min_width_ = std::max(OnMinWidth(context), 0.0F);
  }
  return *min_width_;
}

Constraints Widget::WithPart(Constraints constraints, LayoutContext& context) {
  if (part_ && std::isfinite(constraints.max.width)) {
    const float width = std::min(*part_ * constraints.max.width, limits().max.width);
    constraints.min.width = std::max(width, MinWidth(context));
    constraints.max.width = constraints.min.width;
  }
  return constraints;
}

float Widget::OnMinWidth(LayoutContext& context) { return Measure({}, context).width; }

void Widget::Arrange(const Rect& rect, LayoutContext& context) {
  if (!needs_layout_ && rect == bounds_) {
    return;
  }
  bounds_ = rect;
  needs_layout_ = false;
  OnArrange(context);
  UpdateExtent();
}

void Widget::Paint(Painter& painter) {
  for (const std::unique_ptr<Widget>& child : children_) {
    PaintChild(painter, *child);
  }
}

void Widget::PaintChild(Painter& painter, Widget& child) {
  if (painter.Visible(child.extent_)) {
    child.Paint(painter);
  }
}

void Widget::PaintFaded(Painter& painter, Widget& child, float opacity) {
  // What is painted may ask its Root for something, such as what shapes text, which one that is
  // held does not find by its parents.
  const bool held = child.parent_ == nullptr && child.holder_ != nullptr;
  if (held) {
    child.root_ = child.holder_->FindRoot();
  }
  const std::size_t on_top = painter.on_top();
  if (opacity >= 1) {
    PaintChild(painter, child);
    if (held) {
      painter.PaintOnTop(on_top);
    }
  } else if (opacity > 0 && painter.Visible(child.extent_)) {
    painter.PushOpacity(child.extent_, opacity);
    child.Paint(painter);
    painter.PaintOnTop(on_top);
    painter.PopOpacity();
  }
  if (held) {
    child.root_ = nullptr;
  }
}

void Widget::Enclose() {
  if (!transparent()) {
    return;
  }
  Rect around{};
  for (const std::unique_ptr<Widget>& child : children_) {
    child->Enclose();
    // Ignores empty ones, such as that of a hidden If.
    around = Unite(around, child->bounds_);
  }
  bounds_ = around;
  needs_layout_ = false;
  UpdateExtent();
}

void Widget::UpdateExtent() {
  extent_ = DrawnArea();
  if (!clips_children()) {
    for (const std::unique_ptr<Widget>& child : children_) {
      extent_ = Unite(extent_, child->extent_);
    }
  }
}

Point Widget::FromWindow(Point point) const {
  for (const Widget* above = parent_; above != nullptr; above = above->parent_) {
    const Point offset = above->scroll_offset();
    point = {.x = point.x + offset.x, .y = point.y + offset.y};
  }
  return point;
}

Point Widget::ToWindow(Point point) const {
  for (const Widget* above = parent_; above != nullptr; above = above->parent_) {
    const Point offset = above->scroll_offset();
    point = {.x = point.x - offset.x, .y = point.y - offset.y};
  }
  return point;
}

Rect Widget::PlaceInWindow(const Rect& area) const {
  const Point corner = ToWindow({.x = area.x, .y = area.y});
  return {.x = corner.x, .y = corner.y, .width = area.width, .height = area.height};
}

Rect Widget::ClipInWindow(Rect area) const {
  for (const Widget* above = parent_; above != nullptr; above = above->parent_) {
    if (above->clips_children()) {
      area = Intersect(area, above->PlaceInWindow(above->ClipArea()));
    }
  }
  return area;
}

Widget* Widget::HitTest(Point point) {
  for (const std::unique_ptr<Widget>& child : std::views::reverse(children_)) {
    // Nothing of a child is outside of its extent.
    if (!Contains(child->extent_, point)) {
      continue;
    }
    if (Widget* hit = child->HitTest(point)) {
      return hit;
    }
  }
  return !transparent() && Contains(bounds_, point) ? this : nullptr;
}

std::vector<Widget*> Widget::PlacedChildren() const {
  std::vector<Widget*> list;
  list.reserve(children_.size());
  for (const std::unique_ptr<Widget>& child : children_) {
    if (child->transparent()) {
      list.append_range(child->PlacedChildren());
    } else {
      list.push_back(child.get());
    }
  }
  return list;
}

void Widget::RequestLayout() {
  // Above a widget that is already waiting for a layout, all are waiting.
  for (Widget* widget = this;
       widget != nullptr &&
       (!widget->needs_layout_ || !widget->measurements_.empty() || widget->min_width_.has_value());
       widget = widget->parent_ != nullptr ? widget->parent_ : widget->holder_) {
    widget->needs_layout_ = true;
    widget->measurements_.clear();
    widget->min_width_.reset();
    if (widget->parent_ == nullptr && widget->holder_ != nullptr) {
      widget->holder_->RequestPaint();  // This one is not in a window that could draw a frame.
    }
  }
  RequestPaint();
}

void Widget::Hold(Widget& child) { child.holder_ = this; }

void Widget::TooltipChanged() {
  if (Root* root = FindRoot()) {
    root->TooltipChanged(*this);
  }
}

void Widget::AccessibleChanged() {
  if (Root* root = FindRoot()) {
    root->AccessibleChanged();
  }
}

void Widget::RequestPaint() {
  if (Root* root = FindRoot()) {
    root->Invalidate();
  }
}

void Widget::RequestPaintAt(std::chrono::steady_clock::time_point when) {
  if (Root* root = FindRoot()) {
    root->InvalidateAt(when);
  }
}

std::chrono::steady_clock::time_point Widget::Now() const {
  const Root* root = FindRoot();
  return root != nullptr ? root->Now() : std::chrono::steady_clock::time_point{};
}

void Widget::Slide(Transition& way, float target, float overshoot) const {
  const Root* root = FindRoot();
  if (root != nullptr && root->reduced_motion()) {
    way.Jump(target);
  } else {
    way.MoveTo(target, Now(), overshoot);
  }
}

void Widget::Append(std::unique_ptr<Widget> child) {
  Widget& added = *child;
  child->parent_ = this;
  child->holder_ = nullptr;
  children_.push_back(std::move(child));
  RequestLayout();
  if (Root* root = FindRoot()) {
    added.Attach(*root);
  }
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

std::vector<std::unique_ptr<Widget>> Widget::SetChildren(std::vector<std::unique_ptr<Widget>> added,
                                                         std::span<const size_t> order) {
  if (added.empty() && std::ranges::equal(order, std::views::iota(size_t{0}, children_.size()))) {
    return {};
  }
  std::vector<std::unique_ptr<Widget>> removed = SetChildrenInArrange(std::move(added), order);
  RequestLayout();
  return removed;
}

std::vector<std::unique_ptr<Widget>> Widget::SetChildrenInArrange(
  std::vector<std::unique_ptr<Widget>> added, std::span<const size_t> order) {
  const size_t old_count = children_.size();
  std::vector<bool> stays(old_count + added.size());
  for (const size_t from : order) {
    stays[from] = true;
  }
  Root* const root = FindRoot();
  if (root != nullptr) {
    std::vector<const Widget*> leaving;
    for (size_t i = 0; i < old_count; ++i) {
      if (!stays[i]) {
        leaving.push_back(children_[i].get());
      }
    }
    // Together, or a layer of one could give the focus back to another. Not with none, as when a
    // list only scrolls.
    if (!leaving.empty()) {
      root->Detach(leaving);
    }
  }
  std::vector<Widget*> attached;
  for (std::unique_ptr<Widget>& child : added) {
    attached.push_back(child.get());
    child->parent_ = this;
    child->holder_ = nullptr;
    children_.push_back(std::move(child));
  }
  std::vector<std::unique_ptr<Widget>> next;
  next.reserve(order.size());
  for (const size_t from : order) {
    next.push_back(std::move(children_[from]));
  }
  std::vector<std::unique_ptr<Widget>> removed;
  for (std::unique_ptr<Widget>& child : children_) {
    if (child != nullptr) {
      child->parent_ = nullptr;
      removed.push_back(std::move(child));
    }
  }
  children_ = std::move(next);
  if (root != nullptr) {
    for (Widget* child : attached) {
      child->Attach(*root);
    }
  }
  return removed;
}

void Widget::TextInputChanged(TextChangeCause cause) {
  if (Root* root = FindRoot()) {
    root->TextInputChanged(*this, cause);
  }
}

void Widget::TakeFocus() {
  if (Root* root = FindRoot()) {
    root->TakeFocus(*this);
  }
}

void Widget::RevealFocus() {
  if (Root* root = FindRoot()) {
    root->RevealFocus(*this);
  }
}

void Widget::SetClipboard(ClipboardKind kind, std::string text) {
  if (Root* root = FindRoot()) {
    root->SetClipboard(kind, std::move(text));
  }
}

void Widget::RunJob(std::unique_ptr<detail::Job> job) {
  if (Root* root = FindRoot()) {
    root->RunJob(std::move(job));
  }
}

void Widget::RequestPaste(ClipboardKind kind) {
  if (Root* root = FindRoot()) {
    root->RequestPaste(*this, kind);
  }
}

bool Widget::OpenPopup(Size size, Element content, std::optional<Rect> anchor) {
  Root* root = FindRoot();
  return root != nullptr && root->OpenPopup(*this, size, std::move(content), anchor);
}

void Widget::ClosePopup() {
  if (Root* root = FindRoot()) {
    root->ClosePopup(*this);
  }
}

Shaper* Widget::shaper() const {
  Root* root = FindRoot();
  return root != nullptr ? &root->shaper() : nullptr;
}

bool Widget::HasFocusWithin() const {
  const Root* root = FindRoot();
  return root != nullptr && root->HasFocusWithin(*this);
}

bool Widget::IsInUse() const {
  const Root* root = FindRoot();
  return root != nullptr && root->IsInUse(*this);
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
