// Swipeable, which the user drags aside to reach the actions beside it.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "core/input.hpp"
#include "mimikit/color.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/follow.hpp"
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
// How far the content goes at most past the actions where that does nothing.
constexpr float kGive = 40;
// Fingers that leave the touchpad faster than this decide by their direction, in logical pixels per
// second.
constexpr float kFlick = 300;

// An action beside the content. It has no focus, as it is only there after a swipe.
class ActionWidget final : public Pressable {
 public:
  ActionWidget(SwipeAction action, std::function<void()> on_click)
      : Pressable(Role::kButton, false), color_(action.color), on_click_(std::move(on_click)) {
    if (IsGiven(action.label)) {
      const TextOptions options{.size = style::kSwipeActionLabelSize, .max_lines = 1};
      Append(Text(std::move(action.label), options).Take());
      label_ = children().back().get();
    }
    if (IsGiven(action.icon)) {
      Append(Icon(std::move(action.icon), {.size = style::kIconSize}).Take());
      icon_ = children().back().get();
    }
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
    if (label_ != nullptr && label_fits_) {
      PaintChild(painter, *label_);
    }
    if (icon_ != nullptr) {
      PaintChild(painter, *icon_);
    }
    painter.PopClip();
    painter.set_text_color(outer);
  }

 protected:
  void OnClick() override { on_click_(); }

  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& context) override {
    const Size label = LabelSize(kUnbounded, context);
    return {.width =
              std::max(label.width + (2 * style::kSwipeActionPadding), style::kSwipeActionMinWidth),
            .height = label.height + IconRoom()};
  }

  // The icon above the label, or alone in a row that is too low for both.
  void OnArrange(LayoutContext& context) override {
    const Size label = LabelSize(bounds().width, context);
    label_fits_ = icon_ == nullptr || label.height + IconRoom() <= bounds().height;
    const float height = label_fits_ ? label.height + IconRoom() : style::kIconSize;
    const float middle = bounds().x + (bounds().width / 2);
    const float top = bounds().y + ((bounds().height - height) / 2);
    if (label_ != nullptr) {
      label_->Arrange({.x = middle - (label.width / 2),
                       .y = top + IconRoom(),
                       .width = label.width,
                       .height = label.height},
                      context);
    }
    if (icon_ != nullptr) {
      icon_->Arrange({.x = middle - (style::kIconSize / 2),
                      .y = top,
                      .width = style::kIconSize,
                      .height = style::kIconSize},
                     context);
    }
  }

 private:
  Size LabelSize(float width, LayoutContext& context) const {
    return label_ != nullptr
             ? label_->Measure({.max = {.width = width, .height = kUnbounded}}, context)
             : Size{};
  }
  // The height of the icon, with the gap to the label.
  float IconRoom() const {
    if (icon_ == nullptr) {
      return 0;
    }
    return style::kIconSize + (label_ != nullptr ? style::kSwipeActionLabelGap : 0);
  }

  const ThemedColor color_;
  const std::function<void()> on_click_;
  Widget* label_ = nullptr;  // Null if the app gave none, as for the icon.
  Widget* icon_ = nullptr;
  bool label_fits_ = true;
};

// The actions of one side, in the order they are shown.
struct Side {
  std::vector<ActionWidget*> actions{};
  std::vector<std::function<void()>> on_action{};
  bool full = false;  // A swipe over most of the width runs the outermost one.
  float open = 0;     // How far a swipe that rests open has moved the content.
};

// The content is the first child. The actions lie beside it, outside of bounds(), and a swipe moves
// the view over all of them, as in a Scroll. So those that are not seen take no pointer, but
// assistive technology still finds them.
class SwipeableWidget final : public OneChild<Widget> {
 public:
  SwipeableWidget(SwipeOptions options, Element child) : OneChild(std::move(child), Role::kGroup) {
    leading_.full = !options.leading.empty() && options.leading.front().full_swipe;
    trailing_.full = !options.trailing.empty() && options.trailing.back().full_swipe;
    Follow(by_pointer_effect_, std::move(options.by_pointer),
           [this](bool by_pointer) { by_pointer_ = by_pointer; });
    AddActions(leading_, std::move(options.leading));
    AddActions(trailing_, std::move(options.trailing));
  }

  Point scroll_offset() const override { return {.x = -shown_}; }
  bool clips_children() const override { return true; }
  bool swiped_open() const override { return open_ || shown_ != 0; }
  float SwipedBy(Transition::TimePoint now) const override { return way_.At(now); }

  Widget* HitTest(Point point) override {
    if (!Contains(bounds(), point)) {
      return nullptr;
    }
    // Until it is closed again, a press does nothing: a second click would hit another action, or
    // the content.
    if (!open_ && shown_ != 0) {
      return this;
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

  // Closes to show something in the content. The actions only show by a swipe.
  Rect Reveal(const Rect& area) override {
    const bool in_content =
      area.x < bounds().x + bounds().width && area.x + area.width > bounds().x;
    if (in_content && !held_) {
      if (open_) {
        Settle(0);
      }
      return area;
    }
    // Something out of sight keeps its height, for the views around this one.
    const float left = std::clamp(area.x + shown_, bounds().x, bounds().x + bounds().width);
    const float right =
      std::clamp(area.x + shown_ + area.width, bounds().x, bounds().x + bounds().width);
    return {.x = left, .y = area.y, .width = right - left, .height = area.height};
  }

  bool CanSwipe(float distance, bool fingers) const override {
    if (!fingers && !by_pointer_) {
      return false;
    }
    return swiped_open() || !(distance > 0 ? leading_ : trailing_).actions.empty();
  }

  void OnSwipe(const SwipeEvent& event) override {
    switch (event.phase) {
      case SwipePhase::kMove:
        Drag(event.distance, event.fingers);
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
    // Once it is closed, one more frame finds what is under a resting pointer now.
    const bool closed = std::exchange(shown_, way_.At(now)) != 0 && shown_ == 0;
    if (closed || way_.IsMoving(now) || take_over_.IsMoving(now)) {
      RequestPaint();
    }
    if (shown_ == 0) {
      PaintChild(painter, *children()[0]);
      return;
    }
    painter.PushClip(bounds(), scroll_offset());
    PaintChild(painter, *children()[0]);
    // A selected row that this fills has moved its fill away from below them.
    const bool on_accent = painter.on_accent();
    const Color text = painter.text_color();
    painter.set_on_accent(false);
    PaintActions(painter);
    painter.set_on_accent(on_accent);
    painter.set_text_color(text);
    painter.PopClip();
  }

 protected:
  void OnArrange(LayoutContext& context) override {
    children()[0]->Arrange(bounds(), context);
    const float way = way_.At(Now());
    const float before = SideAt(way).open;
    ArrangeSide(leading_, true, context);
    ArrangeSide(trailing_, false, context);
    const float open = SideAt(way).open;
    if (open_ && !held_ && open != before) {
      shown_ = way > 0 ? open : -open;
      way_.Jump(shown_);
      // Without room there is no side left that it would rest open to.
      open_ = open != 0;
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
  bool IsFull(float way) const {
    return way != 0 && SideAt(way).full && std::abs(way) >= FullAt(SideAt(way));
  }
  // Returns where the content is after a swipe of `way`. It gives ever less past the open actions
  // where going on does nothing.
  float Held(float way) const {
    const Side& side = SideAt(way);
    const float beyond = std::abs(way) - side.open;
    if (side.full || beyond <= 0) {
      return way;
    }
    return std::copysign(side.open + (beyond * kGive / (beyond + kGive)), way);
  }

  // Returns the swipe after which the content is at `way`, the other way round.
  float Unheld(float way) const {
    const Side& side = SideAt(way);
    const float beyond = std::min(std::abs(way) - side.open, kGive - 1);
    if (side.full || beyond <= 0) {
      return way;
    }
    return std::copysign(side.open + (beyond * kGive / (kGive - beyond)), way);
  }

  void Drag(float distance, bool fingers) {
    const float before = way_.At(Now());
    const bool starts = !std::exchange(held_, true);
    if (starts) {
      from_ = Unheld(before);
      // One that starts open does not go on to the actions of the other side.
      const float width = bounds().width;
      least_ = from_ > 0 || trailing_.actions.empty() ? 0 : -width;
      most_ = from_ < 0 || leading_.actions.empty() ? 0 : width;
    }
    const float swiped = std::clamp(from_ + distance, least_, most_);
    if (fingers) {
      from_ = swiped - distance;
    }
    const float way = Held(swiped);
    if (way == before && !starts) {
      return;
    }
    way_.Jump(way);
    shown_ = way;
    Slide(take_over_, IsFull(way) ? 1 : 0);
    RequestPaint();
  }

  void End(float velocity) {
    const float way = way_.At(Now());
    const Side& side = SideAt(way);
    const bool flick = std::abs(velocity) >= kFlick;
    const bool back = flick && velocity * way <= 0;
    if (IsFull(way) && !back) {
      Run(side, &side == &leading_ ? 0 : side.actions.size() - 1);
      return;
    }
    const bool open = flick ? !back : std::abs(way) >= side.open / 2;
    const float rest = way > 0 ? side.open : -side.open;
    Settle(open ? rest : 0);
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
  // Of the swipe: where it started, and how far it can go to each side.
  float from_ = 0;
  float least_ = 0;
  float most_ = 0;
  bool open_ = false;  // It rests open, or is on its way there.
  bool by_pointer_ = true;
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> by_pointer_effect_;
};

}  // namespace

Element Swipeable(SwipeOptions options, Element child) {
  return Element(std::make_unique<SwipeableWidget>(std::move(options), std::move(child)));
}

}  // namespace mimikit
