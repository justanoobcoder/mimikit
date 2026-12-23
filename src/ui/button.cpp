#include "ui/button.hpp"

#include <algorithm>
#include <memory>
#include <utility>

#include "ui/style.hpp"

namespace mimikit {

ButtonWidget::ButtonWidget(ButtonOptions options)
    : Pressable(Role::kButton, std::move(options.disabled)),
      on_click_(std::move(options.on_click)),
      primary_(options.kind == ButtonKind::kPrimary) {
  Append(Text(std::move(options.label)).Take());
  if (!options.icon.is_constant() || options.icon.get() != ImageSource()) {
    Append(Icon(std::move(options.icon), {.size = style::kIconSize}).Take());
  }
}

void ButtonWidget::Paint(Painter& painter) {
  const Theme& theme = painter.theme();
  const bool disabled = look().state == State::kDisabled;
  painter.DrawRect({.rect = bounds(),
                    .radius = style::kButtonRadius,
                    .fill = Fill(theme),
                    .border_width = look().ring ? style::kRingWidth : 0,
                    // The ring has the color of a primary button.
                    .border_color = primary_ ? theme.on_accent : theme.ring});
  const Color outer = painter.text_color();
  if (disabled) {
    painter.set_text_color(theme.disabled_text);
  } else if (primary_) {
    painter.set_text_color(theme.on_accent);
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
  const Size all = MeasureParts(constraints.max, context).all;
  return {.width = all.width + (2 * style::kButtonPaddingX),
          .height = all.height + (2 * style::kButtonPaddingY)};
}

void ButtonWidget::OnArrange(LayoutContext& context) {
  const Parts parts = MeasureParts({.width = bounds().width, .height = bounds().height}, context);
  const float left = bounds().x + ((bounds().width - parts.all.width) / 2);
  const auto place = [&](Widget& child, float x, Size size) {
    child.Arrange({.x = x,
                   .y = bounds().y + ((bounds().height - size.height) / 2),
                   .width = size.width,
                   .height = size.height},
                  context);
  };
  place(*children()[0], left + parts.before, parts.label);
  if (children().size() > 1) {
    place(*children()[1], left, {.width = style::kIconSize, .height = style::kIconSize});
  }
}

ButtonWidget::Parts ButtonWidget::MeasureParts(Size max, LayoutContext& context) const {
  const bool icon = children().size() > 1;
  const float beside = (icon ? style::kIconSize + style::kIconGap : 0) + trailing_width();
  const Size label = children()[0]->Measure(
    {.max = {.width = std::max(max.width - (2 * style::kButtonPaddingX) - beside, 0.0F),
             .height = std::max(max.height - (2 * style::kButtonPaddingY), 0.0F)}},
    context);
  float before = 0;
  if (icon) {
    before = style::kIconSize + (label.width > 0 ? style::kIconGap : 0);
  }
  return {.label = label,
          .before = before,
          .all = {.width = before + label.width + trailing_width(),
                  .height = std::max(label.height, icon ? style::kIconSize : 0)}};
}

Color ButtonWidget::Fill(const Theme& theme) const {
  const Color pressed = primary_ ? theme.accent_pressed : theme.button_pressed;
  if (held() && look().state != State::kDisabled) {
    return pressed;
  }
  switch (look().state) {
    case State::kNormal:
      break;
    case State::kHovered:
      return primary_ ? theme.accent_hovered : theme.button_hovered;
    case State::kPressed:
      return pressed;
    case State::kDisabled:
      return theme.button_disabled;
  }
  return primary_ ? theme.accent : theme.button;
}

Element Button(ButtonOptions options) {
  return Element(std::make_unique<ButtonWidget>(std::move(options)));
}

}  // namespace mimikit
