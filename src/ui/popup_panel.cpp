#include "ui/popup_panel.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <utility>

#include "ui/style.hpp"

namespace mimikit {

PopupPanel::PopupPanel(Element content, const Signal<bool>& open)
    : Widget(Role::kGroup), open_(open) {
  Append(std::move(content).Take());
}

bool PopupPanel::OnKey(const KeyEvent& event) {
  if (event.key != Key::kEscape || !event.pressed) {
    return false;
  }
  open_.set(false);
  return true;
}

void PopupPanel::Paint(Painter& painter) {
  painter.DrawRect({.rect = bounds(),
                    .radius = style::kFieldRadius,
                    .fill = painter.theme().surface,
                    .border_width = style::kFieldBorderWidth,
                    .border_color = painter.theme().surface_border});
  Widget::Paint(painter);
}

Size PopupPanel::OnMeasure(const Constraints& constraints, LayoutContext& /*context*/) {
  return constraints.max;
}

void PopupPanel::OnArrange(LayoutContext& context) {
  constexpr float kAround = style::kPopupPadding;
  children()[0]->Arrange({.x = bounds().x + kAround,
                          .y = bounds().y + kAround,
                          .width = std::max(bounds().width - (2 * kAround), 0.0F),
                          .height = std::max(bounds().height - (2 * kAround), 0.0F)},
                         context);
}

float PopupHeight(std::size_t count, const std::function<Element(std::size_t)>& build, float width,
                  LayoutContext& context) {
  const Constraints row{.min = {.width = width}, .max = {.width = width, .height = kUnbounded}};
  float height = 2 * style::kPopupPadding;
  for (std::size_t index = 0; index < count && height < style::kPopupMaxHeight; ++index) {
    height += build(index).Take()->Measure(row, context).height;
  }
  return std::ceil(std::min(height, style::kPopupMaxHeight));
}

}  // namespace mimikit
