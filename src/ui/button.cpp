#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "mimikit/widgets.hpp"
#include "ui/pressable.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

class ButtonWidget : public Pressable {
 public:
  explicit ButtonWidget(ButtonOptions options)
      : Pressable(Role::kButton, std::move(options.disabled)),
        on_click_(std::move(options.on_click)) {
    Append(Text(std::move(options.label)).Take());
  }

  void Paint(Painter& painter) override {
    const Theme& theme = painter.theme();
    painter.DrawRect({.rect = bounds(),
                      .radius = style::kButtonRadius,
                      .fill = Fill(theme),
                      .border_width = look().ring ? style::kRingWidth : 0,
                      .border_color = theme.ring});
    const Color outer = painter.text_color();
    if (look().state == State::kDisabled) {
      painter.set_text_color(theme.disabled_text);
    }
    Widget::Paint(painter);
    painter.set_text_color(outer);
  }

 protected:
  void OnClick() override {
    if (on_click_) {
      on_click_();
    }
  }
  bool clicks_on_enter() const override { return true; }

  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    const Size label = MeasureLabel(constraints.max, context);
    return {.width = label.width + (2 * style::kButtonPaddingX),
            .height = label.height + (2 * style::kButtonPaddingY)};
  }

  // Puts the label in the middle.
  void OnArrange(LayoutContext& context) override {
    const Size label = MeasureLabel({.width = bounds().width, .height = bounds().height}, context);
    children()[0]->Arrange({.x = bounds().x + ((bounds().width - label.width) / 2),
                            .y = bounds().y + ((bounds().height - label.height) / 2),
                            .width = label.width,
                            .height = label.height},
                           context);
  }

 private:
  // Returns the size of the label in a button of at most `max`.
  Size MeasureLabel(Size max, LayoutContext& context) const {
    return children()[0]->Measure(
      {.max = {.width = std::max(max.width - (2 * style::kButtonPaddingX), 0.0F),
               .height = std::max(max.height - (2 * style::kButtonPaddingY), 0.0F)}},
      context);
  }

  Color Fill(const Theme& theme) const {
    switch (look().state) {
      case State::kNormal:
        break;
      case State::kHovered:
        return theme.button_hovered;
      case State::kPressed:
        return theme.button_pressed;
      case State::kDisabled:
        return theme.button_disabled;
    }
    return theme.button;
  }

  const std::function<void()> on_click_;
};

}  // namespace

Element Button(ButtonOptions options) {
  return Element(std::make_unique<ButtonWidget>(std::move(options)));
}

}  // namespace mimikit
