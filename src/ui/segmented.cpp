// Segmented: a row of choices of which one is chosen.

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/follow.hpp"
#include "ui/pressable.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// Its children are the labels.
class SegmentedWidget final : public Pressable {
 public:
  explicit SegmentedWidget(SegmentedOptions options)
      : Pressable(Role::kRadioGroup, std::move(options.disabled)), selected_(options.selected) {
    for (std::string& item : options.items) {
      Append(Text(std::move(item), {.max_lines = 1}).Take());
    }
    FollowName(std::move(options.accessible_name));
    Follow(selected_effect_, Prop<int>(selected_), [this](int selected) {
      if (selected != shown_) {
        shown_ = selected;
        RequestPaint();
      }
    });
  }

  void OnPointer(const PointerEvent& event) override {
    const std::optional<int> at = SegmentAt(event.position);
    if (at != under_) {
      under_ = at;
      if (look().state != State::kDisabled) {
        RequestPaint();
      }
    }
    if (event.action == PointerAction::kPress && event.button == PointerButton::kPrimary) {
      pressed_ = at;
    }
    Pressable::OnPointer(event);
  }

  bool OnKey(const KeyEvent& event) override {
    if (!event.pressed || HasCommandModifier(event.modifiers) || look().state == State::kDisabled ||
        children().empty()) {
      return false;
    }
    const int last = static_cast<int>(children().size()) - 1;
    // Any place that is not in the list means none.
    const int selected = std::clamp(selected_.Peek(), -1, last + 1);
    int next = 0;
    switch (event.key) {
      case Key::kLeft:
        next = selected - 1;
        break;
      case Key::kRight:
        next = selected + 1;
        break;
      case Key::kHome:
        break;
      case Key::kEnd:
        next = last;
        break;
      default:
        return false;
    }
    selected_.set(std::clamp(next, 0, last));
    return true;
  }

  void Paint(Painter& painter) override {
    const Theme& theme = painter.theme();
    const bool disabled = look().state == State::kDisabled;
    painter.DrawRect({.rect = bounds(),
                      .radius = style::kSegmentRadius + style::kSegmentInset,
                      .border_width = look().ring ? style::kRingWidth : style::kBoxBorderWidth,
                      .border_color = look().ring ? theme.ring : theme.border});
    const Color outer = painter.text_color();
    for (std::size_t i = 0; i < children().size(); ++i) {
      const int place = static_cast<int>(i);
      const bool selected = place == shown_;
      const bool held = place == under_ && look().state == State::kPressed && pressed_ == under_;
      if (selected) {
        painter.DrawRect({.rect = segments_[i],
                          .radius = style::kSegmentRadius,
                          .fill = disabled ? theme.button_disabled : theme.button,
                          .border_width = style::kBoxBorderWidth,
                          .border_color = disabled ? theme.border : theme.field_border});
      } else if (place == under_ &&
                 (look().state == State::kHovered || look().state == State::kPressed)) {
        painter.DrawRect({.rect = segments_[i],
                          .radius = style::kSegmentRadius,
                          .fill = held ? theme.button_pressed : theme.hovered_row});
      }
      if (disabled) {
        painter.set_text_color(theme.disabled_text);
      } else {
        painter.set_text_color(selected || held ? outer : theme.secondary_text);
      }
      if (painter.Visible(segments_[i])) {
        children()[i]->Paint(painter);
      }
    }
    painter.set_text_color(outer);
  }

  void Describe(AccessibleNode& node) const override {
    Pressable::Describe(node);
    node.clickable = false;  // The items are.
  }

  bool DescribeItem(std::size_t child, AccessibleNode& node) const override {
    node.role = Role::kRadioButton;
    node.states.disabled = look().state == State::kDisabled;
    node.states.checkable = true;
    node.states.checked = std::cmp_equal(child, shown_);
    node.clickable = true;
    if (child < segments_.size()) {  // Not before the first layout.
      node.bounds = segments_[child];
    }
    return true;
  }

  bool OnItemAction(std::size_t child, const AccessibleAction& action) override {
    if (action.kind != AccessibleAction::Kind::kClick &&
        action.kind != AccessibleAction::Kind::kSelect) {
      return false;
    }
    selected_.set(static_cast<int>(child));
    return true;
  }

 protected:
  void OnClick() override {
    if (under_ && under_ == pressed_) {
      selected_.set(*under_);
    }
  }

  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& context) override {
    Size size{.width = static_cast<float>(std::max<std::size_t>(children().size(), 1) - 1) *
                       style::kSegmentGap};
    for (const std::unique_ptr<Widget>& label : children()) {
      const Size text = label->Measure({}, context);
      size.width += text.width + (2 * style::kSegmentPaddingX);
      size.height = std::max(size.height, text.height);
    }
    return {.width = size.width + (2 * style::kSegmentInset),
            .height = size.height + (2 * (style::kSegmentPaddingY + style::kSegmentInset))};
  }

  void OnArrange(LayoutContext& context) override {
    segments_.clear();
    float x = bounds().x + style::kSegmentInset;
    for (const std::unique_ptr<Widget>& label : children()) {
      const Size text = label->Measure({}, context);
      const Rect segment{.x = x,
                         .y = bounds().y + style::kSegmentInset,
                         .width = text.width + (2 * style::kSegmentPaddingX),
                         .height = std::max(bounds().height - (2 * style::kSegmentInset), 0.0F)};
      label->Arrange({.x = x + style::kSegmentPaddingX,
                      .y = segment.y + ((segment.height - text.height) / 2),
                      .width = text.width,
                      .height = text.height},
                     context);
      segments_.push_back(segment);
      x += segment.width + style::kSegmentGap;
    }
  }

 private:
  std::optional<int> SegmentAt(Point point) const {
    const auto found = std::ranges::find_if(
      segments_, [point](const Rect& segment) { return Contains(segment, point); });
    return found != segments_.end() ? std::optional(static_cast<int>(found - segments_.begin()))
                                    : std::nullopt;
  }

  const Signal<int> selected_;
  int shown_ = -1;              // The value of `selected_`.
  std::vector<Rect> segments_;  // One around each label, after OnArrange.
  std::optional<int> under_;    // The segment under the pointer, when it last moved here.
  std::optional<int> pressed_;  // The one that the latest press was on.
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> selected_effect_;
};

}  // namespace

Element Segmented(SegmentedOptions options) {
  return Element(std::make_unique<SegmentedWidget>(std::move(options)));
}

}  // namespace mimikit
