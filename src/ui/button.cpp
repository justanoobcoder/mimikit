#include "ui/button.hpp"

#include <algorithm>
#include <memory>
#include <utility>

#include "ui/style.hpp"

namespace mimikit {

ButtonWidget::ButtonWidget(ButtonOptions options)
    : Pressable(Role::kButton, std::move(options.disabled)),
      on_click_(std::move(options.on_click)) {
  Append(Text(std::move(options.label)).Take());
}

void ButtonWidget::Paint(Painter& painter) {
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

void ButtonWidget::OnClick() {
  if (on_click_) {
    on_click_();
  }
}

Size ButtonWidget::OnMeasure(const Constraints& constraints, LayoutContext& context) {
  const Size label = MeasureLabel(constraints.max, context);
  return {.width = label.width + trailing_width() + (2 * style::kButtonPaddingX),
          .height = label.height + (2 * style::kButtonPaddingY)};
}

void ButtonWidget::OnArrange(LayoutContext& context) {
  const Size label = MeasureLabel({.width = bounds().width, .height = bounds().height}, context);
  children()[0]->Arrange({.x = bounds().x + ((bounds().width - label.width - trailing_width()) / 2),
                          .y = bounds().y + ((bounds().height - label.height) / 2),
                          .width = label.width,
                          .height = label.height},
                         context);
}

Size ButtonWidget::MeasureLabel(Size max, LayoutContext& context) const {
  const float around = (2 * style::kButtonPaddingX) + trailing_width();
  return children()[0]->Measure(
    {.max = {.width = std::max(max.width - around, 0.0F),
             .height = std::max(max.height - (2 * style::kButtonPaddingY), 0.0F)}},
    context);
}

Color ButtonWidget::Fill(const Theme& theme) const {
  if (held() && look().state != State::kDisabled) {
    return theme.button_pressed;
  }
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

Element Button(ButtonOptions options) {
  return Element(std::make_unique<ButtonWidget>(std::move(options)));
}

}  // namespace mimikit
