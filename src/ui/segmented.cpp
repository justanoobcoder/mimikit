// Segmented: a row of choices of which one is chosen.

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "mimikit/widgets.hpp"
#include "ui/choices.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// Its children are the labels.
class SegmentedWidget final : public Choices {
 public:
  explicit SegmentedWidget(SegmentedOptions options)
      : Choices(options.selected, std::move(options.disabled), std::move(options.accessible_name)) {
    for (std::string& item : options.items) {
      Append(Text(std::move(item), {.max_lines = 1}).Take());
    }
  }

  void Paint(Painter& painter) override {
    const Theme& theme = painter.theme();
    painter.DrawRect({.rect = bounds(),
                      .radius = style::kSegmentRadius + style::kSegmentInset,
                      .border_width = look().ring ? style::kRingWidth : style::kBoxBorderWidth,
                      .border_color = look().ring ? theme.ring : theme.border});
    const Color outer = painter.text_color();
    for (std::size_t i = 0; i < children().size(); ++i) {
      const ItemState state = StateOf(i);
      const Rect& segment = areas()[i];
      if (state == ItemState::kChosen) {
        painter.DrawRect({.rect = segment,
                          .radius = style::kSegmentRadius,
                          .fill = disabled() ? theme.button_disabled : theme.button,
                          .border_width = style::kBoxBorderWidth,
                          .border_color = FrameColor(theme, false, disabled())});
      } else if (state != ItemState::kNormal) {
        painter.DrawRect(
          {.rect = segment,
           .radius = style::kSegmentRadius,
           .fill = state == ItemState::kPressed ? theme.button_pressed : theme.hovered_field});
      }
      if (disabled()) {
        painter.set_text_color(theme.disabled_text);
      } else {
        painter.set_text_color(state == ItemState::kChosen || state == ItemState::kPressed
                                 ? outer
                                 : theme.secondary_text);
      }
      if (painter.Visible(segment)) {
        children()[i]->Paint(painter);
      }
    }
    painter.set_text_color(outer);
  }

 protected:
  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& context) override {
    Size size{.width = static_cast<float>(std::max<std::size_t>(children().size(), 1) - 1) *
                       style::kSegmentGap};
    for (const std::unique_ptr<Widget>& label : children()) {
      const Size text = label->Measure({}, context);
      size.width += text.width + (2 * style::kSegmentPaddingX);
      size.height = std::max(size.height, text.height);
    }
    return {.width = size.width + (2 * style::kSegmentInset),
            .height = size.height + (2 * (style::kSegmentPaddingY + style::kSegmentInset))};
  }

  void OnArrange(LayoutContext& context) override {
    std::vector<Rect> segments;
    segments.reserve(children().size());
    float x = bounds().x + style::kSegmentInset;
    for (const std::unique_ptr<Widget>& label : children()) {
      const Size text = label->Measure({}, context);
      const Rect segment{.x = x,
                         .y = bounds().y + style::kSegmentInset,
                         .width = text.width + (2 * style::kSegmentPaddingX),
                         .height = std::max(bounds().height - (2 * style::kSegmentInset), 0.0F)};
      label->Arrange({.x = x + style::kSegmentPaddingX,
                      .y = segment.y + ((segment.height - text.height) / 2),
                      .width = text.width,
                      .height = text.height},
                     context);
      segments.push_back(segment);
      x += segment.width + style::kSegmentGap;
    }
    set_areas(std::move(segments));
  }
};

}  // namespace

Element Segmented(SegmentedOptions options) {
  return Element(std::make_unique<SegmentedWidget>(std::move(options)));
}

}  // namespace mimikit
