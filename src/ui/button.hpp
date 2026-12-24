#ifndef MIMIKIT_UI_BUTTON_HPP_
#define MIMIKIT_UI_BUTTON_HPP_

#include <functional>
#include <optional>

#include "mimikit/color.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/prop.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/pressable.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {

// What Button makes, for the widgets that look and behave like one. UI thread only.
class ButtonWidget : public Pressable {
 public:
  explicit ButtonWidget(ButtonOptions options);

  void Paint(Painter& painter) override;
  void Describe(AccessibleNode& node) const override;

 protected:
  void OnClick() override;
  bool clicks_on_enter() const override { return true; }
  // Whether it looks pressed, whatever the pointer and the keys do.
  virtual bool held() const { return false; }
  // The room after the label, for what a subclass draws there.
  virtual float trailing_width() const { return 0; }
  // Draws there. The text color of `painter` is that of the label.
  virtual void PaintTrailing(Painter& /*painter*/) {}

  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override;
  // Puts the icon, the label and the room after it in the middle.
  void OnArrange(LayoutContext& context) override;

 private:
  struct Parts {
    Size label{};
    float before = 0;  // The room of the icon.
    Size all{};        // With the room after the label.
  };

  // Returns the sizes of what is in a button of at most `max`.
  Parts MeasureParts(Size max, LayoutContext& context) const;
  // Returns the colors of a button that is filled by the app or as a primary one.
  std::optional<FillColors> Filled(const Theme& theme) const;
  Color Fill(const Theme& theme, const std::optional<FillColors>& filled) const;
  void FollowColor(std::optional<Effect>& effect, std::optional<Prop<ThemedColor>> color,
                   std::optional<ThemedColor>& shown);

  const std::function<void()> on_click_;
  const ButtonKind kind_;
  const bool selectable_;  // The app says whether it is selected.
  bool selected_ = false;
  // Those of the app; without them, those of the kind.
  std::optional<ThemedColor> fill_;
  std::optional<ThemedColor> color_;
  // Last, so that they stop before what they write to is destroyed.
  std::optional<Effect> selected_effect_;
  std::optional<Effect> fill_effect_;
  std::optional<Effect> color_effect_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_BUTTON_HPP_
