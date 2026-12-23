// Swipeable, which the user drags aside to reach the actions beside it.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "core/input.hpp"
#include "mimikit/color.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/widgets.hpp"
#include "ui/one_child.hpp"
#include "ui/pressable.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/transition.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

constexpr std::chrono::milliseconds kSettleTime{200};
// How long the outermost action takes to push the others away, or to let them back.
constexpr std::chrono::milliseconds kTakeOverTime{120};
// The part of the width after which letting go runs the outermost action, and how far that is at
// least beyond where the swipe rests open.
constexpr float kFullPart = 0.6F;
constexpr float kFullBeyond = 40;
// The part of the width that the actions take at most.
constexpr float kMostOpen = 0.8F;
// Fingers that leave the touchpad faster than this decide by their direction, in logical pixels per
// second.
constexpr float kFlick = 300;

// An action beside the content. It has no focus, as it is only there after a swipe.
class ActionWidget final : public Pressable {
 public:
  ActionWidget(SwipeAction action, std::function<void()> on_click)
      : Pressable(Role::kButton, false), color_(action.color), on_click_(std::move(on_click)) {
    Append(
      Text(std::move(action.label), {.size = style::kSwipeActionLabelSize, .max_lines = 1}).Take());
    Append(Icon(std::move(action.icon), {.size = style::kIconSize}).Take());
  }

  bool tab_stop() const override { return false; }
  bool PressMovesFocus(Point /*point*/) const override { return false; }

  void Describe(AccessibleNode& node) const override {
    Pressable::Describe(node);
    node.states.focusable = false;
  }

  // Draws it as large as `shown`, instead of bounds().
  void PaintIn(Painter& painter, const Rect& shown) {
    Color fill = Resolve(painter.theme(), color_);
    Color on =
      color_ == ThemedColor(ThemeColor::kAccent) ? painter.theme().on_accent : ColorOn(fill);
    if (look().state == State::kHovered || look().state == State::kPressed) {
      // Away from the color on it, as for a primary button.
      fill = Mix(fill, ColorOn(on), look().state == State::kPressed ? 0.3F : 0.12F);
    }
    painter.DrawRect({.rect = shown, .radius = style::kSwipeActionRadius, .fill = fill});
    on.alpha = std::min(shown.width / bounds().width, 1.0F);
    const Color outer = painter.text_color();
    painter.set_text_color(on);
    // In the middle of what is shown.
    painter.PushClip(shown, {.x = bounds().x + (bounds().width / 2) - shown.x - (shown.width / 2)});
    if (label_fits_) {
      PaintChild(painter, *children()[0]);
    }
    PaintChild(painter, *children()[1]);
    painter.PopClip();
    painter.set_text_color(outer);
  }

 protected:
  void OnClick() override { on_click_(); }

  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& context) override {
    const Size label = children()[0]->Measure({}, context);
    return {.width =
              std::max(label.width + (2 * style::kSwipeActionPadding), style::kSwipeActionMinWidth),
            .height = label.height + style::kSwipeActionLabelGap + style::kIconSize};
  }

  // The icon above the label, or alone in a row that is too low for both.
  void OnArrange(LayoutContext& context) override {
    const Size label =
      children()[0]->Measure({.max = {.width = bounds().width, .height = kUnbounded}}, context);
    const float both = style::kIconSize + style::kSwipeActionLabelGap + label.height;
    label_fits_ = both <= bounds().height;
    const float middle = bounds().x + (bounds().width / 2);
    const float top =
      bounds().y + ((bounds().height - (label_fits_ ? both : style::kIconSize)) / 2);
    children()[0]->Arrange({.x = middle - (label.width / 2),
                            .y = top + style::kIconSize + style::kSwipeActionLabelGap,
                            .width = label.width,
                            .height = label.height},
                           context);
    children()[1]->Arrange({.x = middle - (style::kIconSize / 2),
                            .y = top,
                            .width = style::kIconSize,
                            .height = style::kIconSize},
                           context);
  }

 private:
  const ThemedColor color_;
  const std::function<void()> on_click_;
  bool label_fits_ = true;
};

// The actions of one side, in the order they are shown.
struct Side {
  std::vector<ActionWidget*> actions{};
  std::vector<std::function<void()>> on_action{};
  float open = 0;  // How far a swipe that rests open has moved the content.
};

// The content is the first child. The actions lie beside it, outside of bounds(), and a swipe moves
// the view over all of them, as in a Scroll. So those that are not seen take no pointer, but
// assistive technology still finds them.
class SwipeableWidget final : public OneChild<Widget> {
 public:
  SwipeableWidget(SwipeOptions options, Element child) : OneChild(std::move(child), Role::kGroup) {
    AddActions(leading_, std::move(options.leading));
    AddActions(trailing_, std::move(options.trailing));
  }

  Point scroll_offset() const override { return {.x = -shown_}; }
  bool clips_children() const override { return true; }
  bool swiped_open() const override { return open_; }

  Widget* HitTest(Point point) override {
    if (!Contains(bounds(), point)) {
      return nullptr;
    }
    const Point inner{.x = point.x - shown_, .y = point.y};
    for (const Side* side : {&leading_, &trailing_}) {
      for (ActionWidget* action : side->actions) {
        if (Widget* hit = action->HitTest(inner)) {
          return hit;
        }
      }
    }
    // A press on the content of an open one only closes it.
    Widget* hit = open_ ? nullptr : children()[0]->HitTest(inner);
    return hit != nullptr ? hit : this;
  }

  CursorShape cursor(Point /*point*/) const override {
    return held_ ? CursorShape::kGrabbing : CursorShape::kDefault;
  }

  Rect Reveal(const Rect& area) override {
    return Intersect(
      {.x = area.x + shown_, .y = area.y, .width = area.width, .height = area.height}, bounds());
  }

  bool CanSwipe(float distance) const override {
    return open_ || !(distance > 0 ? leading_ : trailing_).actions.empty();
  }

  void OnSwipe(const SwipeEvent& event) override {
    switch (event.phase) {
      case SwipePhase::kMove:
        Follow(event.distance);
        break;
      case SwipePhase::kEnd:
        End(event.velocity);
        break;
      case SwipePhase::kCancel:
      case SwipePhase::kClose:
        Settle(0);
        break;
    }
  }

  void Paint(Painter& painter) override {
    const auto now = painter.now();
    shown_ = way_.At(now);
    if (way_.IsMoving(now) || take_over_.IsMoving(now)) {
      RequestPaint();
    }
    if (shown_ == 0) {
      PaintChild(painter, *children()[0]);
      return;
    }
    painter.PushClip(bounds(), scroll_offset());
    PaintChild(painter, *children()[0]);
    PaintActions(painter);
    painter.PopClip();
  }

 protected:
  void OnArrange(LayoutContext& context) override {
    children()[0]->Arrange(bounds(), context);
    ArrangeSide(leading_, true, context);
    ArrangeSide(trailing_, false, context);
    if (open_ && !held_) {
      way_.Jump(way_.At(Now()) > 0 ? leading_.open : -trailing_.open);
      shown_ = way_.At(Now());
    }
  }

 private:
  void AddActions(Side& side, std::vector<SwipeAction> actions) {
    for (SwipeAction& action : actions) {
      const std::size_t index = side.actions.size();
      side.on_action.push_back(std::move(action.on_action));
      auto widget = std::make_unique<ActionWidget>(std::move(action),
                                                   [this, &side, index] { Run(side, index); });
      side.actions.push_back(widget.get());
      Append(std::move(widget));
    }
  }

  // Puts the actions beside the content, each with a gap towards it.
  void ArrangeSide(Side& side, bool leading, LayoutContext& context) const {
    side.open = 0;
    for (ActionWidget* action : side.actions) {
      side.open += action->Measure({}, context).width + style::kSwipeActionGap;
    }
    const float most = kMostOpen * bounds().width;
    const float scale = side.open > most ? most / side.open : 1;
    side.open *= scale;
    float x = leading ? bounds().x - side.open : bounds().x + bounds().width;
    for (ActionWidget* action : side.actions) {
      const float slot = (action->Measure({}, context).width + style::kSwipeActionGap) * scale;
      const float width = std::max(slot - style::kSwipeActionGap, 0.0F);
      action->Arrange({.x = leading ? x : x + slot - width,
                       .y = bounds().y,
                       .width = width,
                       .height = bounds().height},
                      context);
      x += slot;
    }
  }

  // The side that is seen while the content is moved by `way`.
  const Side& SideAt(float way) const { return way > 0 ? leading_ : trailing_; }
  // How far the content goes before letting go of it runs the outermost action.
  float FullAt(const Side& side) const {
    return std::min(std::max(kFullPart * bounds().width, side.open + kFullBeyond), bounds().width);
  }
  bool IsFull(float way) const { return way != 0 && std::abs(way) >= FullAt(SideAt(way)); }

  void Follow(float distance) {
    if (!held_) {
      held_ = true;
      from_ = way_.At(Now());
    }
    // One that starts open does not go on to the actions of the other side.
    const float width = bounds().width;
    const float least = from_ > 0 || trailing_.actions.empty() ? 0 : -width;
    const float most = from_ < 0 || leading_.actions.empty() ? 0 : width;
    const float way = std::clamp(from_ + distance, least, most);
    way_.Jump(way);
    shown_ = way;
    Slide(take_over_, IsFull(way) ? 1 : 0);
    RequestPaint();
  }

  void End(float velocity) {
    const float way = way_.At(Now());
    const Side& side = SideAt(way);
    if (IsFull(way)) {
      Run(side, &side == &leading_ ? 0 : side.actions.size() - 1);
      return;
    }
    bool open = std::abs(way) >= side.open / 2;
    if (std::abs(velocity) >= kFlick) {
      open = velocity * way > 0;
    }
    const float rest = way > 0 ? side.open : -side.open;
    Settle(open && way != 0 ? rest : 0);
  }

  void Settle(float way) {
    held_ = false;
    open_ = way != 0;
    Slide(way_, way);
    Slide(take_over_, 0);
    RequestPaint();
  }

  void Run(const Side& side, std::size_t index) {
    Settle(0);
    if (side.on_action[index]) {
      side.on_action[index]();  // Last, as it may have the widget removed.
    }
  }

  // Shares the space beside the content among the actions of its side, as they do when it is open,
  // or gives it to the outermost one.
  void PaintActions(Painter& painter) const {
    const Side& side = SideAt(shown_);
    const bool leading = shown_ > 0;
    const float room = std::abs(shown_);
    const float scale = room / side.open;
    const auto slot = [&](const ActionWidget& action) {
      return (action.bounds().width + style::kSwipeActionGap) * scale;
    };
    const ActionWidget* outermost = leading ? side.actions.front() : side.actions.back();
    const float taken = take_over_.At(painter.now());
    const float others = room - slot(*outermost);
    float x = leading ? bounds().x - room : bounds().x + bounds().width;
    for (ActionWidget* action : side.actions) {
      const float width =
        action == outermost ? slot(*action) + (others * taken) : slot(*action) * (1 - taken);
      const float gap = std::min(style::kSwipeActionGap, width);
      if (width > gap) {
        action->PaintIn(painter, {.x = leading ? x : x + gap,
                                  .y = bounds().y,
                                  .width = width - gap,
                                  .height = bounds().height});
      }
      x += width;
    }
  }

  Side leading_;
  Side trailing_;
  Transition way_{kSettleTime};          // Of the content, more than 0 to the right.
  float shown_ = 0;                      // The same as it was last painted, which input goes by.
  Transition take_over_{kTakeOverTime};  // 1 while letting go would run the outermost action.
  bool held_ = false;                    // During a swipe.
  float from_ = 0;                       // Where that started.
  bool open_ = false;                    // It rests open, or is on its way there.
};

}  // namespace

Element Swipeable(SwipeOptions options, Element child) {
  return Element(std::make_unique<SwipeableWidget>(std::move(options), std::move(child)));
}

}  // namespace mimikit
