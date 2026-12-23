// Reorderable, a list whose rows the user moves, and the DragHandle that moves one.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "core/accessibility.hpp"
#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/accessible_name.hpp"
#include "ui/keyed_rows.hpp"
#include "ui/one_child.hpp"
#include "ui/pressable.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/transition.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// How long a row takes to its new place.
constexpr std::chrono::milliseconds kSlideTime{160};

Color Faded(Color color, float part) {
  color.alpha *= part;
  return color;
}

class HandleWidget final : public OneChild<Pressable> {
 public:
  explicit HandleWidget(Element child) : OneChild(std::move(child), Role::kButton, false) {}

  CursorShape cursor(Point /*point*/) const override {
    return press_ ? CursorShape::kGrabbing : CursorShape::kGrab;
  }

  void OnPointer(const PointerEvent& event) override {
    Pressable::OnPointer(event);
    const bool primary = event.button == PointerButton::kPrimary;
    const Point position = ToWindow(event.position);
    if (event.action == PointerAction::kPress && primary) {
      press_ = position;
    } else if (event.action == PointerAction::kMove && press_) {
      if (!dragging_ &&
          std::hypot(position.x - press_->x, position.y - press_->y) >= style::kDragThreshold) {
        dragging_ = Tell({.action = HandleAction::kLift, .position = *press_});
      }
      if (dragging_) {
        Tell({.action = HandleAction::kMove, .position = position});
      }
    } else if (event.action == PointerAction::kRelease && primary) {
      End({.action = HandleAction::kDrop, .position = position});
    } else if (event.action == PointerAction::kLeave) {
      End({.action = HandleAction::kCancel});
    }
  }

  bool OnKey(const KeyEvent& event) override {
    if (!event.pressed) {
      return false;
    }
    if (event.key == Key::kEscape && dragging_) {
      End({.action = HandleAction::kCancel});
      return true;
    }
    const KeyModifiers& held = event.modifiers;
    const bool up = event.key == Key::kUp;
    if ((!up && event.key != Key::kDown) || !held.alt || held.control || held.super || held.shift) {
      return false;
    }
    const bool used = Tell({.action = up ? HandleAction::kStepUp : HandleAction::kStepDown});
    if (used) {
      RevealFocus();
    }
    return used;
  }

  // Without the focus it would get no Escape.
  void OnFocusChange(bool focused, bool ring) override {
    Pressable::OnFocusChange(focused, ring);
    if (!focused && dragging_) {
      End({.action = HandleAction::kCancel});
    }
  }

  void Paint(Painter& painter) override {
    // The pointer is on it for the whole drag, though not on its bounds().
    PaintBehind(painter, dragging_ ? State::kPressed : look().state);
    Widget::Paint(painter);
  }

  void Describe(AccessibleNode& node) const override {
    Pressable::Describe(node);
    node.clickable = false;
    node.movable = true;
  }

  bool OnAction(const AccessibleAction& action) override {
    const bool up = action.kind == AccessibleAction::Kind::kMoveUp;
    return (up || action.kind == AccessibleAction::Kind::kMoveDown) &&
           Tell({.action = up ? HandleAction::kStepUp : HandleAction::kStepDown});
  }

 protected:
  void OnClick() override {}

 private:
  // Returns whether a widget around this one used the event.
  bool Tell(const HandleEvent& event) {
    for (Widget* above = parent(); above != nullptr; above = above->parent()) {
      if (above->OnHandle(*this, event)) {
        return true;
      }
    }
    return false;
  }

  void End(const HandleEvent& event) {
    press_.reset();
    if (std::exchange(dragging_, false)) {
      RequestPaint();  // It no longer looks pressed, also if the list gave the drag up before.
      Tell(event);
    }
  }

  std::optional<Point> press_;  // Where the primary button went down, in the window.
  bool dragging_ = false;
};

// The rows are the children, in the order of the items, and are arranged there. What moves is only
// painted elsewhere.
class ReorderableWidget final : public Widget {
 public:
  ReorderableWidget(std::unique_ptr<detail::KeyedRows> rows, ReorderOptions options)
      : Widget(Role::kList), rows_(std::move(rows)), options_(std::move(options)) {
    name_.Start(*this, options_.accessible_name);
    if (rows_->is_constant()) {
      Sync();
    } else {
      effect_.emplace([this] { Sync(); });
    }
  }

  bool scrolls_at_edges() const override { return drag_.has_value(); }

  bool OnHandle(const Widget& handle, const HandleEvent& event) override {
    switch (event.action) {
      case HandleAction::kLift:
        Lift(RowOf(handle), event.position);
        break;
      case HandleAction::kMove:
        if (drag_) {
          drag_->pointer = event.position;
          RequestPaint();  // Which follows it.
        }
        break;
      case HandleAction::kDrop:
        if (drag_) {
          drag_->pointer = event.position;
          FollowPointer(Now());
          const Drag drag = *drag_;
          Settle();
          Move(drag.row, drag.to);
        }
        break;
      case HandleAction::kCancel:
        Settle();
        break;
      case HandleAction::kStepUp:
      case HandleAction::kStepDown:
        Step(RowOf(handle), event.action == HandleAction::kStepUp);
        break;
    }
    return true;
  }

  void Paint(Painter& painter) override {
    const auto now = painter.now();
    stepped_.reset();
    if (drag_) {
      FollowPointer(now);  // A Scroll around the list may have moved it.
    }
    if (options_.separators) {
      PaintSeparators(painter);
    }
    bool moving = false;
    for (std::size_t i = 0; i < places_.size(); ++i) {
      const Place& place = places_[i];
      moving = moving || place.x.IsMoving(now) || place.y.IsMoving(now) || place.lift.IsMoving(now);
      if (place.lift.At(now) > 0 || (drag_ && drag_->row == i)) {
        painter.AddOnTop([this, i](Painter& top) { PaintLifted(top, i); });
        continue;
      }
      painter.PushOffset(place.Offset(now));
      PaintChild(painter, *children()[i]);
      painter.PopOffset();
    }
    if (moving) {
      RequestPaint();
    }
  }

  void Describe(AccessibleNode& node) const override { node.name = name_.text(); }

  bool DescribeItem(std::size_t child, AccessibleNode& node) const override {
    node.role = Role::kListItem;
    node.index = static_cast<std::int64_t>(child);
    node.count = static_cast<std::int64_t>(children().size());
    return true;
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    Size size;
    for (const std::unique_ptr<Widget>& row : children()) {
      const Size wanted = row->Measure(RowConstraints(constraints.max.width), context);
      size.width = std::max(size.width, wanted.width);
      size.height += wanted.height;
    }
    if (!children().empty()) {
      size.height += Spacing() * static_cast<float>(children().size() - 1);
    }
    return size;
  }

  float OnMinWidth(LayoutContext& context) override {
    float width = 0;
    for (const std::unique_ptr<Widget>& row : children()) {
      width = std::max(width, row->MinWidth(context));
    }
    return width;
  }

  void OnArrange(LayoutContext& context) override {
    arranged_ = true;
    float top = 0;
    for (std::size_t i = 0; i < places_.size(); ++i) {
      Widget& row = *children()[i];
      const float height = row.Measure(RowConstraints(bounds().width), context).height;
      row.Arrange(
        {.x = bounds().x, .y = bounds().y + top, .width = bounds().width, .height = height},
        context);
      Place& place = places_[i];
      if (const std::optional<float> from = std::exchange(place.from, std::nullopt)) {
        place.y.Jump(*from - top);
        place.y.MoveTo(0, Now());
      }
      place.arranged = true;
      top += height + Spacing();
    }
  }

 private:
  // Where a row is painted.
  struct Place {
    // Away from its bounds().
    Transition x{kSlideTime};
    Transition y{kSlideTime};
    Transition lift{kSlideTime};  // 1 while it is dragged: over everything else, with a shadow.
    bool arranged = false;
    // Where it was painted below the top of the list, before the rows changed. Until it is
    // arranged among the new ones.
    std::optional<float> from{};

    Point Offset(Transition::TimePoint now) const { return {.x = x.At(now), .y = y.At(now)}; }
  };

  struct Drag {
    std::size_t row = 0;
    std::size_t to = 0;  // Its place if it was dropped now.
    Point pointer{};     // In the window.
    Point grab{};        // The pointer, from the top left corner of the row.
  };

  static Constraints RowConstraints(float width) {
    return {.max = {.width = width, .height = kUnbounded}};
  }

  float Spacing() const {
    return options_.gap + (options_.separators ? style::kSeparatorWidth : 0);
  }

  // Makes the children follow the items.
  void Sync() {
    const std::vector<std::size_t> from = rows_->Update();
    const std::size_t old_count = children().size();
    bool same = from.size() == old_count;
    bool reordered = false;
    std::size_t next = 0;  // One more than the old place of the last row that stays.
    for (std::size_t i = 0; i < from.size(); ++i) {
      same = same && from[i] == i;
      if (from[i] != detail::kNewRow) {
        reordered = reordered || from[i] < next;
        next = from[i] + 1;
      }
    }
    if (same) {
      return;
    }
    const detail::UntrackedScope untracked;
    Settle();  // The places that the drag is about are gone.
    const auto now = Now();
    if (const auto stepped = std::exchange(stepped_, std::nullopt); stepped && reordered) {
      // Over the row that it passes.
      places_[*stepped].lift.Jump(1);
      places_[*stepped].lift.MoveTo(0, now);
    }
    // Where only some rows came or went, those at rest are at their new places at once.
    for (std::size_t i = 0; i < old_count; ++i) {
      Place& place = places_[i];
      const float offset = place.y.At(now);
      if (place.arranged && !place.from && (reordered || offset != 0)) {
        place.from = children()[i]->bounds().y - bounds().y + offset;
      }
    }
    arranged_ = false;
    std::vector<Place> places;
    places.reserve(from.size());
    for (const std::size_t old : from) {
      places.push_back(old == detail::kNewRow ? Place{} : places_[old]);
    }
    places_ = std::move(places);
    RowOrder rows = BuildRows(*rows_, from, old_count);
    // The rows that are gone are destroyed here, once they are out of the tree.
    SetChildren(std::move(rows.added), rows.order);
  }

  // Returns the place of the row that `handle` is in.
  std::size_t RowOf(const Widget& handle) const {
    const Widget* row = &handle;
    while (row->parent() != this) {
      row = row->parent();
    }
    return static_cast<std::size_t>(
      std::ranges::find(children(), row, &std::unique_ptr<Widget>::get) - children().begin());
  }

  void Lift(std::size_t row, Point pointer) {
    if (!arranged_) {
      return;  // It is not known yet where the rows are.
    }
    const auto now = Now();
    const Rect& bounds = children()[row]->bounds();
    const Point offset = places_[row].Offset(now);  // It may still be on its way from a drop.
    const Point at = PointerIn(pointer);
    drag_ = Drag{.row = row,
                 .to = row,
                 .pointer = pointer,
                 .grab = {.x = at.x - bounds.x - offset.x, .y = at.y - bounds.y - offset.y}};
    places_[row].lift.MoveTo(1, now);
    RequestPaint();
  }

  // Turns a point of the window into the coordinates of the bounds() of the rows.
  Point PointerIn(Point pointer) const { return children()[0]->FromWindow(pointer); }

  // Puts the dragged row where the pointer is, and has the others make room for it.
  void FollowPointer(Transition::TimePoint now) {
    const Rect& own = children()[drag_->row]->bounds();
    const Point pointer = PointerIn(drag_->pointer);
    const float top = pointer.y - drag_->grab.y;
    places_[drag_->row].x.Jump(pointer.x - drag_->grab.x - own.x);
    places_[drag_->row].y.Jump(top - own.y);
    const auto middle = [this](std::size_t row) {
      const Rect& bounds = children()[row]->bounds();
      return bounds.y + (bounds.height / 2);
    };
    // Past the middle of where a row stands at rest, not of where it is now, so that the rows do
    // not go back and forth under a still pointer.
    std::size_t to = drag_->row;
    while (to + 1 < places_.size() && top + own.height > middle(to + 1)) {
      ++to;
    }
    if (to == drag_->row) {
      while (to > 0 && top < middle(to - 1)) {
        --to;
      }
    }
    drag_->to = to;
    const float room = own.height + Spacing();
    for (std::size_t i = 0; i < places_.size(); ++i) {
      if (i > drag_->row) {
        places_[i].y.MoveTo(i <= to ? -room : 0, now);
      } else if (i < drag_->row) {
        places_[i].y.MoveTo(i >= to ? room : 0, now);
      }
    }
  }

  // Ends a drag. All rows go to their bounds(), from where they are.
  void Settle() {
    if (!drag_) {
      return;
    }
    drag_.reset();
    const auto now = Now();
    for (Place& place : places_) {
      place.x.MoveTo(0, now);
      place.y.MoveTo(0, now);
      place.lift.MoveTo(0, now);
    }
    RequestPaint();
  }

  // The user moved the row at `from` to `to`. What the app then does runs after the handler.
  void Move(std::size_t from, std::size_t to) {
    if (from != to && options_.on_move) {
      options_.on_move(from, to);
    }
  }

  void Step(std::size_t row, bool up) {
    if (drag_ || (up ? row == 0 : row + 1 == places_.size())) {
      return;
    }
    stepped_ = row;
    Move(row, up ? row - 1 : row + 1);
  }

  // Between the rows as they would be if the dragged one was dropped now.
  void PaintSeparators(Painter& painter) {
    float y = bounds().y;
    for (std::size_t i = 0; i + 1 < places_.size(); ++i) {
      std::size_t row = i;
      if (drag_ && i == drag_->to) {
        row = drag_->row;
      } else if (drag_ && i >= drag_->row && i < drag_->to) {
        row = i + 1;
      } else if (drag_ && i <= drag_->row && i > drag_->to) {
        row = i - 1;
      }
      y += children()[row]->bounds().height;
      const Rect line{.x = bounds().x,
                      .y = y + (options_.gap / 2),
                      .width = bounds().width,
                      .height = style::kSeparatorWidth};
      if (painter.Visible(line)) {
        painter.DrawSeparator({.x = line.x, .y = line.y}, line.width, painter.theme().border);
      }
      y += Spacing();
    }
  }

  void PaintLifted(Painter& painter, std::size_t row) {
    const Theme& theme = painter.theme();
    const float lift = places_[row].lift.At(painter.now());
    Widget& widget = *children()[row];
    painter.PushOffset(places_[row].Offset(painter.now()));
    Rect shadow = widget.bounds();
    shadow.y += style::kLiftedShadowDrop;
    painter.DrawRect({.rect = shadow,
                      .radius = style::kLiftedShadowBlur,
                      .fill = Faded(theme.shadow, lift),
                      .blur = style::kLiftedShadowBlur});
    painter.DrawRect({.rect = widget.bounds(),
                      .radius = style::kLiftedRadius,
                      .fill = Faded(theme.surface, lift),
                      .border_width = style::kBoxBorderWidth,
                      .border_color = Faded(theme.surface_border, lift)});
    PaintChild(painter, widget);
    painter.PopOffset();
  }

  const std::unique_ptr<detail::KeyedRows> rows_;
  const ReorderOptions options_;
  std::vector<Place> places_;  // Of the children, in their order.
  bool arranged_ = false;      // As the children are now.
  std::optional<Drag> drag_;
  // The row that a key asked the app to move, until the next frame.
  std::optional<std::size_t> stepped_;
  AccessibleName name_;
  // Last, so that it stops before what it uses is destroyed.
  std::optional<Effect> effect_;
};

}  // namespace

Element DragHandle(Element child) {
  return Element(std::make_unique<HandleWidget>(std::move(child)));
}

namespace detail {

Element MakeReorderable(std::unique_ptr<KeyedRows> rows, ReorderOptions options) {
  return Element(std::make_unique<ReorderableWidget>(std::move(rows), std::move(options)));
}

}  // namespace detail
}  // namespace mimikit
