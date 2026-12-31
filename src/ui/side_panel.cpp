// SidePanel, which docks a panel beside the content or floats it over that.

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <utility>

#include "core/input.hpp"
#include "mimikit/color.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/divider.hpp"
#include "ui/follow.hpp"
#include "ui/one_child.hpp"
#include "ui/root.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/transition.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

constexpr std::chrono::milliseconds kSlideTime{200};
// How far a floating panel bounces past its place as it comes out, for Transition::MoveTo.
constexpr float kOvershoot = 0.8F;
// A panel that slides in from further away bounces no further than from here, which stays within
// style::kFloatingPanelMargin, so that one that fills the window is not cut off.
constexpr float kBounceLength = 250;
// How long the pointer may be away before the panel hides, as when it only strays from it.
constexpr std::chrono::milliseconds kHideDelay{100};
// How near to the edge the pointer brings out the panel. More than style::kResizeZone, which is
// lost to resizing the window where mimikit draws its title bar.
constexpr float kRevealZone = 10;

// Holds the panel and shows it moved while it slides, so that sliding lays nothing out.
class SlidingPanel final : public OneChild<Widget> {
 public:
  explicit SlidingPanel(Element panel) : OneChild(std::move(panel), Role::kGroup) {}

  void set_offset(Point offset) { offset_ = offset; }

  Point scroll_offset() const override { return offset_; }

  Widget* HitTest(Point point) override {
    const Point inner{.x = point.x + offset_.x, .y = point.y + offset_.y};
    if (!Contains(bounds(), inner)) {
      return nullptr;
    }
    Widget* const hit = children()[0]->HitTest(inner);
    return hit != nullptr ? hit : this;
  }

 private:
  Point offset_{};
};

class SidePanelWidget final : public Widget {
 public:
  SidePanelWidget(SidePanelOptions options, Element panel, Element content)
      : Widget(Role::kGroup),
        horizontal_(options.side == PanelSide::kLeft || options.side == PanelSide::kRight),
        at_end_(options.side == PanelSide::kRight || options.side == PanelSide::kBottom),
        bounce_(options.bounce),
        pinned_(std::move(options.pinned)) {
    auto sliding = std::make_unique<SlidingPanel>(std::move(panel));
    panel_ = sliding.get();
    std::unique_ptr<Widget> beside = std::move(content).Take();
    content_ = beside.get();
    // Tab goes through them as they lie in the window.
    Append(at_end_ ? std::move(beside) : std::move(sliding));
    if (options.resize) {
      auto divider = std::make_unique<Divider>(options.side, *std::move(options.resize));
      divider_ = divider.get();
      Append(std::move(divider));
    }
    Append(at_end_ ? std::move(sliding) : std::move(beside));
    Follow(fill_effect_, std::move(options.fill), [this](const ThemedColor& fill) {
      fill_ = fill;
      RequestPaint();
    });
    docked_ = pinned_.Peek();
    way_.Jump(docked_ ? 1 : 0);
    effect_.emplace([this] {
      const bool pinned = pinned_.get();
      const detail::UntrackedScope untracked;
      if (pinned != docked_) {
        SetDocked(pinned);
      }
    });
    if (options.handle) {
      hide_effect_.emplace([this, requests = options.handle->requests(),
                            last = options.handle->requests().Peek()] mutable {
        const uint64_t count = requests.get();
        const detail::UntrackedScope untracked;
        if (std::exchange(last, count) != count && open_) {
          Hide();
        }
      });
    }
  }

  bool clips_children() const override { return true; }

  Widget* HitTest(Point point) override {
    if (!Contains(bounds(), point)) {
      return nullptr;
    }
    // It lies over both.
    if (docked_ && divider_ != nullptr && Contains(divider_->bounds(), point)) {
      return divider_;
    }
    // One on its way out takes no input.
    if (docked_ || open_) {
      UpdateOffset(Now());
      if (Widget* const hit = panel_->HitTest(point)) {
        return hit;
      }
      // The content does not get the pointer in the gap around the panel, where that stays open.
      if (open_ && Contains(Reach(), point)) {
        return this;
      }
    }
    // Where the panel is about to come out, so that another SidePanel in the content does not open
    // its own in a corner that both have.
    if (const Root* const root = FindRoot(); !docked_ && !open_ && !waits_ && root != nullptr &&
                                             !root->pressing() &&
                                             Contains(AtSide(kRevealZone), point)) {
      return this;
    }
    Widget* const hit = content_->HitTest(point);
    return hit != nullptr ? hit : this;
  }

  bool OnKey(const KeyEvent& event) override {
    if (!open_ || !event.pressed || event.key != Key::kEscape ||
        HasCommandModifier(event.modifiers) || !panel_->HasFocusWithin()) {
      return false;
    }
    Hide();
    return true;
  }

  void OnPointerWithin(std::optional<Point> point) override {
    Root* const root = FindRoot();
    if (point) {
      past_edge_ = false;
      // Told again in each paint, also at the same place.
      if (point != pointer_) {
        before_ = pointer_.value_or(*point);
      }
    } else if (open_ && pointer_ && root != nullptr && root->PointerIsAway() &&
               WentPastSide(*pointer_)) {
      past_edge_ = true;
    }
    pointer_ = point;
    Update();
  }
  void OnUseChange() override { Update(); }

  void Paint(Painter& painter) override {
    // For the end of the delay, and for what holds the panel open and ends without a word here,
    // such as a popup.
    Update();
    const Point before = panel_->scroll_offset();
    UpdateOffset(painter.now());
    // Also after the last step: the Root has placed a popup of the panel before this paint.
    if (way_.IsMoving(painter.now()) ||
        (way_.At(painter.now()) > 0 && panel_->scroll_offset() != before)) {
      RequestPaint();
    }
    painter.PushClip(bounds(), {});
    PaintChild(painter, *content_);
    if (way_.At(painter.now()) > 0) {
      const Point offset = panel_->scroll_offset();
      painter.PushOffset({.x = -offset.x, .y = -offset.y});
      PaintPanel(painter);
      painter.PopOffset();
    }
    if (docked_ && divider_ != nullptr) {
      PaintChild(painter, *divider_);
    }
    painter.PopClip();
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    if (!docked_) {
      return content_->Measure({.max = constraints.max}, context);
    }
    const Size panel = MeasurePanel({}, constraints.max, constraints.max, context);
    const float taken = Along(panel) + style::kSeparatorWidth;
    Size rest = constraints.max;
    float& along = horizontal_ ? rest.width : rest.height;
    along = std::max(along - taken, 0.0F);
    const Size content = content_->Measure({.max = rest}, context);
    return horizontal_ ? Size{.width = taken + content.width,
                              .height = std::max(panel.height, content.height)}
                       : Size{.width = std::max(panel.width, content.width),
                              .height = taken + content.height};
  }

  float OnMinWidth(LayoutContext& context) override {
    const float content = content_->MinWidth(context);
    if (!docked_) {
      return content;
    }
    if (horizontal_ && divider_ != nullptr) {
      return std::max(divider_->least(), divider_->least_panel() + content);
    }
    // At the left or the right, the panel does not shrink.
    return horizontal_ ? panel_->Measure({}, context).width + style::kSeparatorWidth + content
                       : std::max(panel_->MinWidth(context), content);
  }

  void OnArrange(LayoutContext& context) override {
    const float margin = docked_ ? 0 : style::kFloatingPanelMargin;
    const Size room{.width = std::max(bounds().width - (2 * margin), 0.0F),
                    .height = std::max(bounds().height - (2 * margin), 0.0F)};
    const Size least = horizontal_ ? Size{.height = room.height} : Size{.width = room.width};
    const float length = Along(MeasurePanel(least, room, Extent(), context));
    Rect panel = AtSide(margin + length);
    // Without the margin, which is at the outer side along the axis, and at both across it.
    if (horizontal_) {
      panel = {.x = at_end_ ? panel.x : panel.x + margin,
               .y = panel.y + margin,
               .width = length,
               .height = room.height};
    } else {
      panel = {.x = panel.x + margin,
               .y = at_end_ ? panel.y : panel.y + margin,
               .width = room.width,
               .height = length};
    }
    panel_->Arrange(panel, context);
    Rect content = bounds();
    if (docked_) {
      const float taken = std::min(length + style::kSeparatorWidth, Along(Extent()));
      (horizontal_ ? content.width : content.height) -= taken;
      if (!at_end_) {
        (horizontal_ ? content.x : content.y) += taken;
      }
    }
    content_->Arrange(content, context);
    if (divider_ != nullptr && docked_) {
      divider_->Place(bounds(), length, context);
    } else if (divider_ != nullptr) {
      divider_->Hide(context);
    }
  }

 private:
  float Along(Size size) const { return horizontal_ ? size.width : size.height; }
  Size Extent() const { return {.width = bounds().width, .height = bounds().height}; }

  // Measures the panel between `least` and `most` in a widget of `all`.
  Size MeasurePanel(Size least, Size most, Size all, LayoutContext& context) {
    if (divider_ != nullptr) {
      float& longest = horizontal_ ? most.width : most.height;
      longest = std::min(divider_->Fit(Along(all)), longest);
      (horizontal_ ? least.width : least.height) = longest;
    }
    return panel_->Measure({.min = least, .max = most}, context);
  }

  // Returns the part of bounds() up to `depth` from the edge of the panel.
  Rect AtSide(float depth) const {
    Rect area = bounds();
    const float cut = std::max(Along(Extent()) - depth, 0.0F);
    (horizontal_ ? area.width : area.height) -= cut;
    if (at_end_) {
      (horizontal_ ? area.x : area.y) += cut;
    }
    return area;
  }

  float PanelLength() const {
    return horizontal_ ? panel_->bounds().width : panel_->bounds().height;
  }

  // Whether the pointer, whose last place was `last`, went out past the edge of the panel, as far
  // as its last movement tells, or without one the nearest edge.
  bool WentPastSide(Point last) const {
    if (Contains(AtSide(kRevealZone), last)) {
      return true;
    }
    const Rect& all = bounds();
    // From the top left corner, and from the one across.
    const Point start{.x = last.x - all.x, .y = last.y - all.y};
    const Point end{.x = all.width - start.x, .y = all.height - start.y};
    const Point way{.x = last.x - before_.x, .y = last.y - before_.y};
    // How many more such movements it takes to an edge.
    const auto steps = [&way](float distance, float speed) {
      if (way == Point{}) {
        return distance;
      }
      return speed > 0 ? distance / speed : kUnbounded;
    };
    const float left = steps(start.x, -way.x);
    const float top = steps(start.y, -way.y);
    const float right = steps(end.x, way.x);
    const float bottom = steps(end.y, way.y);
    const float across = at_end_ ? right : left;
    const float down = at_end_ ? bottom : top;
    return (horizontal_ ? across : down) <= std::min({left, top, right, bottom});
  }

  // Returns where the pointer holds the floating panel open: on it and in the gap around it.
  Rect Reach() const { return AtSide(PanelLength() + (2 * style::kFloatingPanelMargin)); }

  void SetDocked(bool docked) {
    docked_ = docked;
    hide_at_.reset();
    if (docked) {
      open_ = false;
      Slide(way_, 1);
    } else {
      Hide();
    }
    RequestLayout();
  }

  void Open() {
    open_ = true;
    Slide(way_, 1, bounce_ ? kOvershoot : 0);
    RequestPaint();
  }

  // Hides the panel until the pointer comes to the edge anew, or the focus comes into the panel.
  void Hide() {
    open_ = false;
    waits_ = true;
    past_edge_ = false;
    hide_at_.reset();
    Slide(way_, 0);
    RequestPaint();
    if (Root* const root = FindRoot()) {
      root->ReleaseInput(*panel_);
    }
  }

  // Opens a panel that is not docked, or has it hide after a while, as the pointer and the focus
  // say. Runs in the Paint of the Root too, so it must ask for no layout.
  void Update() {
    Root* const root = FindRoot();
    if (docked_ || root == nullptr) {
      return;
    }
    if (!open_) {
      const bool at_edge = pointer_ && Contains(AtSide(kRevealZone), *pointer_);
      waits_ = waits_ && at_edge;
      // Something may be dragged to the edge.
      if (root->MustShow(*panel_) || (at_edge && !waits_ && !root->pressing())) {
        Open();
      }
      return;
    }
    past_edge_ = past_edge_ && root->PointerIsAway();
    if (past_edge_) {
      root->InvalidateOnReturn();  // Again, if it was back for less than a frame.
    }
    if (past_edge_ || (pointer_ && Contains(Reach(), *pointer_)) || root->HoldsOpen(*panel_)) {
      hide_at_.reset();
      return;
    }
    const auto now = Now();
    if (!hide_at_) {
      hide_at_ = now + kHideDelay;
      RequestPaintAt(*hide_at_);
    } else if (now >= *hide_at_) {
      Hide();
    }
  }

  // Moves the panel to where it is at `now`: from beyond the edge, shadow and all, to its place.
  void UpdateOffset(Transition::TimePoint now) {
    const float beyond =
      docked_ ? style::kSeparatorWidth : style::kFloatingPanelMargin + style::kFloatingShadowBlur;
    const float length = PanelLength() + beyond;
    const float way = way_.At(now);
    float left = length * (1 - way);
    if (way > 1) {
      // One that is docked while it bounces leaves no gap at the edge.
      left = docked_ ? 0 : std::min(length, kBounceLength) * (1 - way);
    }
    const float offset = at_end_ ? -left : left;
    panel_->set_offset(horizontal_ ? Point{.x = offset} : Point{.y = offset});
  }

  void PaintPanel(Painter& painter) {
    const Theme& theme = painter.theme();
    const Rect& rect = panel_->bounds();
    const Color fill = Resolve(theme, fill_);
    if (docked_) {
      painter.DrawRect({.rect = rect, .fill = fill});
      if (horizontal_) {
        const float x = at_end_ ? rect.x - style::kSeparatorWidth : rect.x + rect.width;
        painter.DrawVerticalSeparator({.x = x, .y = rect.y}, rect.height, theme.border);
      } else {
        const float y = at_end_ ? rect.y - style::kSeparatorWidth : rect.y + rect.height;
        painter.DrawSeparator({.x = rect.x, .y = y}, rect.width, theme.border);
      }
    } else {
      painter.DrawRect({.rect = rect,
                        .radius = style::kFloatingShadowBlur,
                        .fill = theme.shadow,
                        .blur = style::kFloatingShadowBlur});
      painter.DrawRect({.rect = rect,
                        .radius = style::kFloatingPanelRadius,
                        .fill = fill,
                        .border_width = style::kBoxBorderWidth,
                        .border_color = theme.surface_border});
    }
    const OnSidebar on_sidebar(painter, fill_);
    // Not PaintChild, which does not know that the panel is moved.
    panel_->Paint(painter);
  }

  const bool horizontal_;  // At the left or the right.
  const bool at_end_;      // At the right or the bottom.
  const bool bounce_;
  const Signal<bool> pinned_;
  SlidingPanel* panel_ = nullptr;  // The two children.
  Widget* content_ = nullptr;
  Divider* divider_ = nullptr;  // Between them, or null without one.
  ThemedColor fill_;
  bool docked_ = false;  // As `pinned_` says.
  bool open_ = false;    // It floats over the content.
  bool waits_ = false;   // It was hidden with the pointer at the edge, which must leave that first.
  // The pointer went past the edge of the open panel, out of the window, and has not come back.
  bool past_edge_ = false;
  std::optional<Point> pointer_;                  // While it is over this widget.
  Point before_{};                                // Its place before that, for the way it goes.
  std::optional<Transition::TimePoint> hide_at_;  // While nothing holds the open panel.
  Transition way_{kSlideTime};  // From 0, out of sight, to 1, and a bit past that.
  // Last, so that they stop before what they use is destroyed.
  std::optional<Effect> fill_effect_;
  std::optional<Effect> effect_;
  std::optional<Effect> hide_effect_;
};

}  // namespace

Element SidePanel(SidePanelOptions options, Element panel, Element content) {
  return Element(
    std::make_unique<SidePanelWidget>(std::move(options), std::move(panel), std::move(content)));
}

}  // namespace mimikit
