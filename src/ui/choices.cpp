#include "ui/choices.hpp"

#include <algorithm>
#include <utility>

#include "ui/follow.hpp"

namespace mimikit {

Choices::Choices(const Signal<int>& selected, Prop<bool> disabled,
                 Prop<std::string> accessible_name)
    : Pressable(Role::kRadioGroup, std::move(disabled)), selected_(selected) {
  FollowName(std::move(accessible_name));
  Follow(selected_effect_, Prop<int>(selected_), [this](int place) {
    if (place != shown_) {
      shown_ = place;
      RequestPaint();
    }
  });
}

void Choices::OnPointer(const PointerEvent& event) {
  if (event.action == PointerAction::kPress && event.button == PointerButton::kPrimary) {
    pressed_ = ItemAt(event.position);
  }
  Pressable::OnPointer(event);
}

void Choices::OnPointerWithin(std::optional<Point> point) {
  const std::optional<int> at = point ? ItemAt(*point) : std::nullopt;
  if (at != under_) {
    under_ = at;
    if (!disabled()) {
      RequestPaint();
    }
  }
}

bool Choices::OnKey(const KeyEvent& event) {
  if (!event.pressed || HasCommandModifier(event.modifiers) || disabled() || children().empty()) {
    return false;
  }
  switch (event.key) {
    case Key::kLeft:
      Choose(chosen() - 1);
      return true;
    case Key::kRight:
      Choose(chosen() + 1);
      return true;
    case Key::kHome:
      Choose(0);
      return true;
    case Key::kEnd:
      Choose(static_cast<int>(children().size()) - 1);
      return true;
    default:
      return false;
  }
}

void Choices::Describe(AccessibleNode& node) const {
  Pressable::Describe(node);
  node.clickable = false;  // The items are.
}

bool Choices::DescribeItem(std::size_t child, AccessibleNode& node) const {
  node.role = Role::kRadioButton;
  node.states.disabled = disabled();
  node.states.checkable = true;
  node.states.checked = std::cmp_equal(child, shown_);
  node.clickable = true;
  if (child < areas_.size()) {  // Not before the first layout.
    node.bounds = areas_[child];
  }
  return true;
}

bool Choices::OnItemAction(std::size_t child, const AccessibleAction& action) {
  if (action.kind != AccessibleAction::Kind::kClick &&
      action.kind != AccessibleAction::Kind::kSelect) {
    return false;
  }
  selected_.set(static_cast<int>(child));
  return true;
}

void Choices::OnClick() {
  if (under_ && under_ == pressed_) {
    selected_.set(*under_);
  }
}

int Choices::chosen() const {
  return std::clamp(selected_.Peek(), -1, static_cast<int>(children().size()));
}

void Choices::Choose(int place) {
  selected_.set(std::clamp(place, 0, static_cast<int>(children().size()) - 1));
}

Choices::ItemState Choices::StateOf(std::size_t item) const {
  const int place = static_cast<int>(item);
  if (place == shown_) {
    return ItemState::kChosen;
  }
  if (place == under_) {
    if (look().state == State::kPressed && pressed_ == under_) {
      return ItemState::kPressed;
    }
    if (look().state == State::kHovered || look().state == State::kPressed) {
      return ItemState::kHovered;
    }
  }
  return ItemState::kNormal;
}

std::optional<int> Choices::ItemAt(Point point) const {
  const auto found =
    std::ranges::find_if(areas_, [point](const Rect& area) { return Contains(area, point); });
  return found != areas_.end() ? std::optional(static_cast<int>(found - areas_.begin()))
                               : std::nullopt;
}

}  // namespace mimikit
