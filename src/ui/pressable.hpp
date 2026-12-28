#ifndef MIMIKIT_UI_PRESSABLE_HPP_
#define MIMIKIT_UI_PRESSABLE_HPP_

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include "core/input.hpp"
#include "mimikit/prop.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/accessible_name.hpp"
#include "ui/widget.hpp"

namespace mimikit {

// A widget that is clicked as a whole, by the primary pointer button or Space, as a button is. It
// can be disabled, and keeps track of how it should look.
class Pressable : public Widget {
 public:
  bool focusable() const override { return !disabled_; }
  // The children do not take the pointer.
  Widget* HitTest(Point point) override { return Contains(bounds(), point) ? this : nullptr; }
  CursorShape cursor(Point /*point*/) const override {
    return disabled_ ? CursorShape::kDefault : CursorShape::kPointer;
  }
  void OnPointer(const PointerEvent& event) override;
  bool OnKey(const KeyEvent& event) override;
  void OnHover(bool hovered) override;
  void OnFocusChange(bool focused, bool ring) override;
  void OnKeysLost() override;
  // As something that a click does something to.
  void Describe(AccessibleNode& node) const override;
  bool OnAction(const AccessibleAction& action) override;

 protected:
  enum class State : uint8_t { kNormal, kHovered, kPressed, kDisabled };

  struct Look {
    State state = State::kNormal;
    bool ring = false;  // Shows that it has the keyboard focus.

    bool operator==(const Look&) const = default;
  };

  Pressable(Role role, Prop<bool> disabled);

  // What to paint. A change of it asks for a repaint.
  const Look& look() const { return look_; }

  // Follows what the app calls the widget. Call it once.
  void FollowName(Prop<std::string> name) { name_.Start(*this, std::move(name)); }

  // Draws the background of a widget that only has one under the pointer, as it is in `state`, with
  // the focus ring.
  void PaintBehind(Painter& painter, State state) const;

  // How the widget was clicked, for OnClick.
  const Click& click() const { return click_; }
  // May destroy the widget through signals, though only after the handler returned.
  virtual void OnClick() = 0;
  // It looks pressed from now on, or no longer. As for Widget::OnHover, this may be in a Paint.
  virtual void OnPressChange(bool /*pressed*/) {}
  // Whether Enter clicks too; if not, it goes to the parent.
  virtual bool clicks_on_enter() const { return false; }

 private:
  void ClickWith(const KeyModifiers& held);
  Look CurrentLook() const;
  // Asks for a repaint if the widget no longer looks as it did.
  void Restyle();
  void SetDisabled(bool disabled);

  bool disabled_ = false;
  bool hovered_ = false;
  bool armed_ = false;  // The primary pointer button went down on it.
  bool space_down_ = false;
  bool ring_ = false;
  Look look_;
  Click click_;
  AccessibleName name_;
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> disabled_effect_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_PRESSABLE_HPP_
