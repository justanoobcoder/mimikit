#ifndef MIMIKIT_UI_CHOICES_HPP_
#define MIMIKIT_UI_CHOICES_HPP_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/input.hpp"
#include "mimikit/prop.hpp"
#include "mimikit/signal.hpp"
#include "ui/pressable.hpp"

namespace mimikit {

// A widget whose children are items, of which one is chosen by the pointer, the keys or assistive
// technology. A subclass appends the children, says in OnArrange where each item is, and paints
// them.
class Choices : public Pressable {
 public:
  void OnPointer(const PointerEvent& event) override;
  void OnPointerWithin(std::optional<Point> point) override;
  // Left, Right, Home and End.
  bool OnKey(const KeyEvent& event) override;
  void Describe(AccessibleNode& node) const override;
  bool DescribeItem(std::size_t child, AccessibleNode& node) const override;
  bool OnItemAction(std::size_t child, const AccessibleAction& action) override;

 protected:
  // How an item looks. A disabled one that is not chosen is kNormal.
  enum class ItemState : uint8_t { kNormal, kHovered, kPressed, kChosen };

  Choices(const Signal<int>& selected, Prop<bool> disabled, Prop<std::string> accessible_name);

  void OnClick() override;

  // Where the items are, in the coordinates of bounds().
  const std::vector<Rect>& areas() const { return areas_; }
  void set_areas(std::vector<Rect> areas) { areas_ = std::move(areas); }
  bool disabled() const { return look().state == State::kDisabled; }
  // The chosen place; -1 or the number of items for one before or after all of them.
  int chosen() const;
  // Chooses the item at `place`, or the nearest one.
  void Choose(int place);
  ItemState StateOf(std::size_t item) const;

 private:
  std::optional<int> ItemAt(Point point) const;

  const Signal<int> selected_;
  int shown_ = -1;              // The value of `selected_`.
  std::vector<Rect> areas_;     // Of each item, after OnArrange.
  std::optional<int> under_;    // The item under the pointer.
  std::optional<int> pressed_;  // The one that the latest press was on.
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> selected_effect_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_CHOICES_HPP_
