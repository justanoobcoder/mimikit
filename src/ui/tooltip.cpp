#include "ui/tooltip.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "text/text_layout.hpp"
#include "ui/follow.hpp"
#include "ui/one_child.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// Its one child, with a tooltip on it, which the Root shows.
class TooltipWidget : public OneChild<Widget> {
 public:
  TooltipWidget(Element child, Prop<std::string> text) : OneChild(std::move(child), Role::kGroup) {
    Follow(text_effect_, std::move(text), [this](std::string value) {
      text_ = std::move(value);
      RequestPaint();  // Also while it is not shown, as assistive technology reads it.
    });
  }

  const std::string* tooltip() const override { return &text_; }

 private:
  std::string text_;
  std::optional<Effect> text_effect_;  // Last, so that it stops before what it writes to.
};

}  // namespace

void PaintTooltip(Painter& painter, Shaper& shaper, const std::string& text, const Rect& child,
                  Size window) {
  if (text.empty() || IsEmpty(child)) {
    return;
  }
  const float wrap =
    std::max(std::min(style::kTooltipMaxWidth, window.width) - (2 * style::kTooltipPaddingX), 0.0F);
  const auto layout = TextLayout::Create(shaper, text, {.size = style::kTextSize}, wrap);
  if (!layout) {
    return;  // Without fonts, which the Text widgets report.
  }
  Rect box{.width = layout->size().width + (2 * style::kTooltipPaddingX),
           .height = layout->size().height + (2 * style::kTooltipPaddingY)};
  box.x = std::clamp(child.x + ((child.width - box.width) / 2), 0.0F,
                     std::max(window.width - box.width, 0.0F));
  box.y = child.y + child.height + style::kTooltipGap;
  if (box.y + box.height > window.height) {
    box.y = std::max(child.y - style::kTooltipGap - box.height, 0.0F);
  }
  const Theme& theme = painter.theme();
  painter.DrawRect({.rect = box,
                    .radius = style::kFieldRadius,
                    .fill = theme.surface,
                    .border_width = style::kFieldBorderWidth,
                    .border_color = theme.surface_border});
  painter.DrawText(*layout,
                   {.x = box.x + style::kTooltipPaddingX, .y = box.y + style::kTooltipPaddingY},
                   theme.text);
}

Element Tooltip(Element child, Prop<std::string> text) {
  return Element(std::make_unique<TooltipWidget>(std::move(child), std::move(text)));
}

}  // namespace mimikit
