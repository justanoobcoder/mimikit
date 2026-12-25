#ifndef MIMIKIT_UI_DIVIDER_HPP_
#define MIMIKIT_UI_DIVIDER_HPP_

#include <optional>
#include <string>

#include "core/input.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/accessible_name.hpp"
#include "ui/widget.hpp"

namespace mimikit {

// What the user drags to resize the panel of a Split or a SidePanel, which draws the line between
// that and the content. This one lies over the line and a bit of both sides, and only draws itself
// while it is used.
class Divider final : public Widget {
 public:
  // The panel is at `side`.
  Divider(PanelSide side, PanelResize options);

  // Returns the length of the panel in a widget of `room`, along the axis that it is resized on.
  float Fit(float room) const;
  // The shortest that the panel, the line and the content can be together.
  float least() const;
  // The same with its line, without the content.
  float least_panel() const;
  // Puts the divider on the line of a panel of `length` in `area`, which both share.
  void Place(const Rect& area, float length, LayoutContext& context);
  // Without a panel or content beside it, it is nowhere.
  void Hide(LayoutContext& context);

  bool focusable() const override { return shown_; }
  // The user goes on where they typed.
  bool PressMovesFocus(Point /*point*/) const override { return false; }
  bool drags() const override { return true; }
  CursorShape cursor(Point point) const override;
  void OnPointer(const PointerEvent& event) override;
  bool OnKey(const KeyEvent& event) override;
  void OnHover(bool hovered) override;
  void OnFocusChange(bool focused, bool ring) override;
  void Describe(AccessibleNode& node) const override;
  bool OnAction(const AccessibleAction& action) override;
  void Paint(Painter& painter) override;

 protected:
  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& /*context*/) override {
    return {};
  }

 private:
  struct Drag {
    float from = 0;    // Of the pointer.
    float length = 0;  // Of the panel at that time.
  };

  // Returns the longest that the panel can be in `room`.
  float Longest(float room) const;
  float Along(Point point) const { return horizontal_ ? point.x : point.y; }
  // Makes the panel as long as `length`, or as near to that as it can be.
  void Resize(float length);

  const bool horizontal_;  // The panel is at the left or the right.
  const bool at_end_;      // At the right or the bottom.
  const PanelResize options_;
  bool shown_ = false;
  float room_ = 0;    // As in the last layout.
  float length_ = 0;  // Of the panel then.
  std::optional<Drag> drag_;
  bool hovered_ = false;
  bool ring_ = false;
  AccessibleName name_;
  // Last, so that it stops before what it uses is destroyed.
  std::optional<Effect> size_effect_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_DIVIDER_HPP_
