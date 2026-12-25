#include "ui/tooltip.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "text/unicode.hpp"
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
      if (value != text_) {
        text_ = std::move(value);
        TooltipChanged();
      }
    });
  }

  const std::string* tooltip() const override { return &text_; }

 private:
  std::string text_;
  std::optional<Effect> text_effect_;  // Last, so that it stops before what it writes to.
};

}  // namespace

std::unique_ptr<Widget> MakeTooltip(const std::string& text) {
  return text.empty() ? nullptr : Text(text).Take();
}

std::unique_ptr<Widget> MakeLinkTooltip(const LinkTooltip& of_app, const std::string& target) {
  std::vector<TextPart> parts =
    of_app ? of_app(target) : std::vector<TextPart>{{.text = DefaultLinkTooltip(target)}};
  if (std::ranges::all_of(parts, &std::string::empty, &TextPart::text)) {
    return nullptr;
  }
  return RichText(std::move(parts), {.text = {.max_lines = style::kLinkTooltipLines,
                                              .direction = TextDirection::kLeftToRight}})
    .Take();
}

std::string DefaultLinkTooltip(const std::string& target) {
  const size_t end = FloorCodePoint(target, std::min(target.size(), style::kLinkTooltipBytes));
  const std::string_view start = std::string_view(target).substr(0, end);
  const DecodedText decoded = DecodeUtf8(start);
  std::string shown;
  for (size_t i = 0; i < decoded.code_points.size(); ++i) {
    const size_t at = decoded.offsets[i];
    const std::string_view bytes = start.substr(at, decoded.offsets[i + 1] - at);
    const char32_t c = decoded.code_points[i];
    if (!IsControl(c) && !IsNewline(c) && !IsDefaultIgnorable(c)) {
      shown += bytes;
      continue;
    }
    for (const char byte : bytes) {
      shown += std::format("%{:02X}", static_cast<uint8_t>(byte));
    }
  }
  if (end < target.size()) {
    shown += "\u2026";
  }
  return shown;
}

void PaintTooltip(Painter& painter, Shaper& shaper, Widget& content, const Rect& child,
                  Size window) {
  if (IsEmpty(child)) {
    return;
  }
  const float wrap =
    std::max(std::min(style::kTooltipMaxWidth, window.width) - (2 * style::kTooltipPaddingX), 0.0F);
  LayoutContext context{.shaper = shaper};
  const Size size = content.Measure({.max = {.width = wrap, .height = kUnbounded}}, context);
  if (size.height <= 0) {
    return;  // Without fonts, which the Text widgets report.
  }
  Rect box{.width = size.width + (2 * style::kTooltipPaddingX),
           .height = size.height + (2 * style::kTooltipPaddingY)};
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
  content.Arrange({.x = box.x + style::kTooltipPaddingX,
                   .y = box.y + style::kTooltipPaddingY,
                   .width = size.width,
                   .height = size.height},
                  context);
  content.Paint(painter);
}

Element Tooltip(Element child, Prop<std::string> text) {
  return Element(std::make_unique<TooltipWidget>(std::move(child), std::move(text)));
}

}  // namespace mimikit
