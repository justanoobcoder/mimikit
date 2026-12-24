#include "ui/button.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

#include "ui/follow.hpp"
#include "ui/style.hpp"

namespace mimikit {

ButtonWidget::ButtonWidget(ButtonOptions options)
    : Pressable(Role::kButton, std::move(options.disabled)),
      on_click_(std::move(options.on_click)),
      kind_(options.kind),
      selectable_(IsGiven(options.selected)) {
  Append(Text(std::move(options.label)).Take());
  if (IsGiven(options.icon)) {
    Append(Icon(std::move(options.icon), {.size = style::kIconSize}).Take());
  }
  FollowName(std::move(options.accessible_name));
  Follow(selected_effect_, std::move(options.selected), [this](bool selected) {
    if (selected != selected_) {
      selected_ = selected;
      RequestPaint();
    }
  });
  FollowColor(fill_effect_, std::move(options.fill), fill_);
  FollowColor(color_effect_, std::move(options.color), color_);
}

void ButtonWidget::Paint(Painter& painter) {
  const Theme& theme = painter.theme();
  const std::optional<FillColors> filled = Filled(theme);
  const State state = look().state;
  // A flat button at rest shows no fill, so what is on it lies on what is behind the button.
  const bool shows_fill =
    filled && (kind_ != ButtonKind::kFlat || held() || state != State::kNormal);
  painter.DrawRect({.rect = bounds(),
                    .radius = style::kButtonRadius,
                    .fill = Fill(theme, filled),
                    .border_width = look().ring ? style::kRingWidth : 0,
                    // The usual ring might not show on the fill.
                    .border_color = shows_fill ? filled->on : theme.ring});
  const Color outer = painter.text_color();
  if (state == State::kDisabled) {
    painter.set_text_color(theme.disabled_text);
  } else if (color_) {
    painter.set_text_color(Resolve(theme, *color_));
  } else if (shows_fill) {
    painter.set_text_color(filled->on);
  }
  Widget::Paint(painter);
  PaintTrailing(painter);
  painter.set_text_color(outer);
}

void ButtonWidget::Describe(AccessibleNode& node) const {
  Pressable::Describe(node);
  node.states.selectable = selectable_;
  node.states.selected = selected_;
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

std::optional<FillColors> ButtonWidget::Filled(const Theme& theme) const {
  if (fill_ ? *fill_ == ThemedColor(ThemeColor::kAccent) : kind_ == ButtonKind::kPrimary) {
    return FillColors{.normal = theme.accent,
                      .hovered = theme.accent_hovered,
                      .pressed = theme.accent_pressed,
                      .on = theme.on_accent};
  }
  if (!fill_) {
    return std::nullopt;
  }
  return ColorsOfFill(
    Resolve(theme, *fill_), theme.background,
    color_.transform([&theme](const ThemedColor& color) { return Resolve(theme, color); }));
}

Color ButtonWidget::Fill(const Theme& theme, const std::optional<FillColors>& filled) const {
  const bool flat = kind_ == ButtonKind::kFlat;
  if (look().state == State::kDisabled) {
    return flat ? Color{.alpha = 0} : theme.button_disabled;
  }
  if (held() || look().state == State::kPressed) {
    return filled ? filled->pressed : theme.button_pressed;
  }
  if (selected_ && !filled) {
    return theme.selected_row;
  }
  if (look().state == State::kHovered) {
    return filled ? filled->hovered : theme.button_hovered;
  }
  if (flat) {
    return {.alpha = 0};
  }
  return filled ? filled->normal : theme.button;
}

void ButtonWidget::FollowColor(std::optional<Effect>& effect,
                               std::optional<Prop<ThemedColor>> color,
                               std::optional<ThemedColor>& shown) {
  if (color) {
    Follow(effect, *std::move(color), [this, &shown](ThemedColor value) {
      if (value != shown) {
        shown = value;
        RequestPaint();
      }
    });
  }
}

Element Button(ButtonOptions options) {
  return Element(std::make_unique<ButtonWidget>(std::move(options)));
}

}  // namespace mimikit
