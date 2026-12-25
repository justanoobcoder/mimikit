#include <memory>
#include <optional>
#include <utility>

#include "mimikit/color.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/follow.hpp"
#include "ui/follow_color.hpp"
#include "ui/one_child.hpp"
#include "ui/pressable.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

class ClickableWidget final : public OneChild<Pressable> {
 public:
  ClickableWidget(ClickableOptions options, Element child)
      : OneChild(std::move(child), Role::kButton, std::move(options.disabled)),
        on_click_(std::move(options.on_click)),
        radius_(options.radius),
        selectable_(IsGiven(options.selected)) {
    FollowName(std::move(options.accessible_name));
    FollowShown(*this, selected_effect_, std::move(options.selected), selected_);
    FollowColor(*this, selected_fill_effect_, std::move(options.selected_fill), selected_fill_);
    FollowColor(*this, hover_fill_effect_, std::move(options.hover_fill), hover_fill_);
  }

  void Paint(Painter& painter) override {
    const Theme& theme = painter.theme();
    const Color fill = Fill(theme);
    if (look().ring || fill.alpha > 0) {
      painter.DrawRect({.rect = bounds(),
                        .radius = radius_,
                        .fill = fill,
                        .border_width = look().ring ? style::kRingWidth : 0,
                        .border_color = theme.ring});
    }
    const Color outer = painter.text_color();
    if (look().state == State::kDisabled) {
      painter.set_text_color(theme.disabled_text);
    }
    Widget::Paint(painter);
    painter.set_text_color(outer);
  }

  void Describe(AccessibleNode& node) const override {
    Pressable::Describe(node);
    node.states.selectable = selectable_;
    node.states.selected = selected_;
  }

 protected:
  void OnClick() override {
    if (on_click_) {
      on_click_(click());
    }
  }
  bool clicks_on_enter() const override { return true; }

 private:
  Color Fill(const Theme& theme) const {
    const bool pressed = look().state == State::kPressed;
    const bool hovered = look().state == State::kHovered;
    if (selected_) {
      const Color normal = selected_fill_ ? Resolve(theme, *selected_fill_) : theme.selected_row;
      const FillColors shades = ColorsOfFill(normal, theme.background, std::nullopt);
      if (pressed) {
        return shades.pressed;
      }
      return hovered ? shades.hovered : normal;
    }
    if (!pressed && !hovered) {
      return {.alpha = 0};
    }
    if (hover_fill_) {
      return Resolve(theme, *hover_fill_);
    }
    return pressed ? theme.button_pressed : theme.button_hovered;
  }

  const ClickHandler on_click_;
  const float radius_;
  const bool selectable_;  // The app says whether it is selected.
  bool selected_ = false;
  // Those of the app; without them, those of the theme.
  std::optional<ThemedColor> selected_fill_;
  std::optional<ThemedColor> hover_fill_;
  // Last, so that they stop before what they write to is destroyed.
  std::optional<Effect> selected_effect_;
  std::optional<Effect> selected_fill_effect_;
  std::optional<Effect> hover_fill_effect_;
};

}  // namespace

Element Clickable(ClickableOptions options, Element child) {
  return Element(std::make_unique<ClickableWidget>(std::move(options), std::move(child)));
}

}  // namespace mimikit
