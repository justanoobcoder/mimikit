#include "ui/popup_panel.hpp"

#include <algorithm>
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

}  // namespace mimikit
