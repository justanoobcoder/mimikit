#include <algorithm>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <utility>

#include "core/input.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/shortcut.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/accessible_name.hpp"
#include "ui/align.hpp"
#include "ui/layer_owner.hpp"
#include "ui/one_child.hpp"
#include "ui/root.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// Where something is along one axis.
struct Extent {
  float start = 0;
  float end = 0;

  float length() const { return end - start; }
};

// Returns where a panel that would like to be `wanted` long goes in `area`, beside `anchor`: after
// it or before it as asked, or on the other side if it only fits there, or there is more room.
Extent PlaceBeside(Extent anchor, Extent area, float wanted, bool after) {
  const float before_room = anchor.start - style::kPopoverGap - area.start;
  const float after_room = area.end - anchor.end - style::kPopoverGap;
  const float asked = after ? after_room : before_room;
  const float other = after ? before_room : after_room;
  if (wanted > asked && other > asked) {
    after = !after;
  }
  const float room = std::max({after ? after_room : before_room, style::kPopoverLeastRoom});
  const float length = std::min({wanted, room, area.length()});
  const float start =
    after ? anchor.end + style::kPopoverGap : anchor.start - style::kPopoverGap - length;
  const float kept = std::clamp(start, area.start, area.end - length);
  return {.start = kept, .end = kept + length};
}

// Returns where a panel that would like to be `wanted` long goes along the side of `anchor`.
Extent PlaceAlong(Extent anchor, Extent area, float wanted, Align align) {
  if (align == Align::kStretch) {
    wanted = std::max(wanted, anchor.length());
  }
  const float length = std::min(wanted, area.length());
  float start = anchor.start;
  if (align == Align::kCenter) {
    start += (anchor.length() - length) / 2;
  } else if (align == Align::kEnd) {
    start = anchor.end - length;
  }
  start = std::clamp(start, area.start, area.end - length);
  return {.start = start, .end = start + length};
}

// The top of the layer or the card of an open popover. It covers the window, but shows and takes
// the pointer only at its panel, which has its one child.
class PopoverPanel : public Widget {
 public:
  // `owner` is what the popover is beside, and must outlive the panel.
  PopoverPanel(std::shared_ptr<const PopoverOptions> options, const Widget& owner, Element content)
      : Widget(Role::kDialog), options_(std::move(options)), owner_(owner) {
    Append(std::move(content).Take());
    name_.Start(*this, options_->accessible_name);
  }

  void Describe(AccessibleNode& node) const override {
    node.name = name_.text();
    node.bounds = panel_;
    node.states.modal = options_->takes_focus;
  }

  // Null beside the panel.
  Widget* HitTest(Point point) override {
    return Contains(panel_, point) ? Widget::HitTest(point) : nullptr;
  }

  bool keeps_focus() const override { return !options_->takes_focus; }
  std::span<const WindowShortcut> shortcuts() const override { return options_->shortcuts; }

  bool OnKey(const KeyEvent& event) override {
    if (!event.pressed || event.key != Key::kEscape || HasCommandModifier(event.modifiers)) {
      return false;
    }
    // A held key does not go on to what is below.
    if (!event.repeated) {
      Close();
    }
    return true;
  }

  bool OnPressOutside() override {
    Close();
    return !hidden_;
  }

  void OnOwnerArranged(const Rect& area) override {
    const Rect place = owner_.PlaceInWindow(owner_.bounds());
    const Rect seen = owner_.ClipInWindow(Intersect(place, area));
    // A modal one stays in sight, at the edge nearest to an anchor that is not.
    const bool hidden = !options_->takes_focus && IsEmpty(seen);
    const Rect anchor = IsEmpty(seen) ? place : seen;
    if (anchor != anchor_ || hidden != hidden_) {
      anchor_ = anchor;
      hidden_ = hidden;
      RequestLayout();
    }
  }

  // Closes a card once the focus has left its owner.
  void OnFocusSettled() override {
    Root& root = *FindRoot();
    const bool focused = root.HoldsFocus(owner_);
    if (std::exchange(focused_, focused) && !focused) {
      // Not at once, as effects of the app must not run into the Paint.
      root.Post([open = options_->open] { open.set(false); });
    }
  }

  void Paint(Painter& painter) override {
    if (hidden_) {
      return;
    }
    const Theme& theme = painter.theme();
    painter.DrawRect({.rect = panel_,
                      .radius = style::kPopoverShadowBlur,
                      .fill = theme.shadow,
                      .blur = style::kPopoverShadowBlur});
    painter.DrawRect({.rect = panel_,
                      .radius = style::kFieldRadius,
                      .fill = theme.surface,
                      .border_width = style::kFieldBorderWidth,
                      .border_color = theme.surface_border});
    Widget::Paint(painter);
  }

 protected:
  void OnAttach(Root& root) override { focused_ = root.HoldsFocus(owner_); }

  // The size of the window, which the Root gives it.
  Size OnMeasure(const Constraints& constraints, LayoutContext& /*context*/) override {
    return constraints.max;
  }

  void OnArrange(LayoutContext& context) override {
    Widget& child = *children()[0];
    if (hidden_) {
      panel_ = {};
      child.Arrange({}, context);
      return;
    }
    const bool below = options_->side == PopoverSide::kBelow;
    const bool stacked = below || options_->side == PopoverSide::kAbove;
    const Extent across = Within(bounds().x, bounds().width);
    const Extent down = Within(bounds().y, bounds().height);
    const Extent anchor_across{.start = anchor_.x, .end = anchor_.x + anchor_.width};
    const Extent anchor_down{.start = anchor_.y, .end = anchor_.y + anchor_.height};
    const float paddings = 2 * options_->padding;
    float most = across.length();
    if (!stacked) {
      const float room =
        std::max(anchor_across.start - across.start, across.end - anchor_across.end);
      most = std::min(std::max(room - style::kPopoverGap, style::kPopoverLeastRoom), most);
    }
    // The height without a limit, so that a growing child does not fill the window.
    Size wanted = child.Measure(
      {.max = {.width = std::max(most - paddings, 0.0F), .height = kUnbounded}}, context);
    wanted.width += paddings;
    wanted.height += paddings;
    const Extent columns =
      stacked
        ? PlaceAlong(anchor_across, across, wanted.width, options_->align)
        : PlaceBeside(anchor_across, across, wanted.width, options_->side == PopoverSide::kRight);
    const Extent rows = stacked ? PlaceBeside(anchor_down, down, wanted.height, below)
                                : PlaceAlong(anchor_down, down, wanted.height, options_->align);
    panel_ = {
      .x = columns.start, .y = rows.start, .width = columns.length(), .height = rows.length()};
    child.Arrange({.x = panel_.x + options_->padding,
                   .y = panel_.y + options_->padding,
                   .width = std::max(panel_.width - paddings, 0.0F),
                   .height = std::max(panel_.height - paddings, 0.0F)},
                  context);
  }

 private:
  void Close() const {
    FindRoot()->FinishEdit();  // The app may use the text once it is closed.
    options_->open.set(false);
  }

  // Returns the part of one side of the window that a panel may take.
  static Extent Within(float start, float length) {
    const float margin = std::min(style::kPopoverMargin, length / 2);
    return {.start = start + margin, .end = start + length - margin};
  }

  const std::shared_ptr<const PopoverOptions> options_;
  const Widget& owner_;
  Rect anchor_{};         // What is seen of the owner, in the window.
  bool hidden_ = false;   // Nothing is seen of it.
  bool focused_ = false;  // The owner held the focus when that was last asked.
  Rect panel_{};
  AccessibleName name_;
};

// The anchor, which layout cannot tell from the one of the app. Owns the panel while it is open.
class PopoverWidget : public LayerOwner<OneChild<Widget>> {
 public:
  PopoverWidget(PopoverOptions options, Element anchor, std::function<Element()> builder)
      : LayerOwner(std::move(anchor), Role::kGroup), takes_focus_(options.takes_focus) {
    const Signal<bool> open = options.open;
    Start(open, takes_focus_ ? LayerKind::kModal : LayerKind::kCard,
          [this, options = std::make_shared<const PopoverOptions>(std::move(options)),
           builder = std::move(builder)] {
            return std::make_unique<PopoverPanel>(options, *this, builder());
          });
  }

  bool only_places() const override { return true; }

  // The focus stays in the anchor, so its keys come by here.
  std::span<const WindowShortcut> shortcuts() const override {
    return HasCard() ? layer()->shortcuts() : std::span<const WindowShortcut>();
  }
  bool OnKey(const KeyEvent& event) override { return HasCard() && layer()->OnKey(event); }

 private:
  bool HasCard() const { return !takes_focus_ && layer() != nullptr; }

  const bool takes_focus_;
};

}  // namespace

Element Popover(PopoverOptions options, Element anchor, std::function<Element()> builder) {
  return Element(
    std::make_unique<PopoverWidget>(std::move(options), std::move(anchor), std::move(builder)));
}

}  // namespace mimikit
