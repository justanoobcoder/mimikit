#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "text/text_layout.hpp"
#include "ui/follow.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

class TextWidget : public Widget {
 public:
  TextWidget(Prop<std::string> text, TextOptions options)
      : Widget(Role::kText),
        style_{.font = {.family = std::move(options.family), .weight = options.weight},
               .size = options.size.value_or(style::kTextSize)},
        max_lines_(options.max_lines) {
    // The effects only store what they read: the text is shaped when it is laid out.
    Follow(text_effect_, std::move(text), [this](std::string value) { SetText(std::move(value)); });
    if (options.color) {
      Follow(color_effect_, *std::move(options.color),
             [this](ThemedColor value) { SetColor(value); });
    }
  }

  float line_height() const override {
    if (!layout_) {
      return 0;
    }
    const TextLine& line = layout_->lines().front();
    return line.ascent + line.descent;
  }

  void Paint(Painter& painter) override {
    if (layout_) {
      painter.DrawText(*layout_, {.x = bounds().x, .y = bounds().y},
                       color_ ? Resolve(painter.theme(), *color_) : painter.text_color());
    }
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    std::optional<float> width;
    if (std::isfinite(constraints.max.width)) {
      width = constraints.max.width;
    }
    Wrap(width, context);
    return layout_ ? layout_->size() : Size{};
  }

  // The longest word, or with a limit of lines the ellipsis.
  float OnMinWidth(LayoutContext& context) override {
    Prepare(context);
    if (!prepared_) {
      return 0;
    }
    return max_lines_ > 0 ? std::min(prepared_->EllipsisWidth(), prepared_->natural_width())
                          : prepared_->min_width();
  }

  // The width may differ from the one that was measured with.
  void OnArrange(LayoutContext& context) override { Wrap(bounds().width, context); }

 private:
  void SetText(std::string text) {
    if (text == text_) {
      return;
    }
    text_ = std::move(text);
    outdated_ = true;
    RequestLayout();
  }

  void SetColor(ThemedColor color) {
    if (color == color_) {
      return;
    }
    color_ = color;
    RequestPaint();
  }

  // Makes `prepared_` show `text_`. Leaves it empty if the text cannot be shaped.
  void Prepare(LayoutContext& context) {
    if (outdated_) {
      outdated_ = false;
      prepared_.reset();
      layout_.reset();
      auto prepared = PreparedText::Create(context.shaper, text_, style_);
      if (prepared) {
        prepared_.emplace(*std::move(prepared));
      } else {
        context.error = std::move(prepared).error();
      }
    }
  }

  // Makes `layout_` the text wrapped at `width`. Leaves it empty if the text cannot be shaped.
  void Wrap(std::optional<float> width, LayoutContext& context) {
    Prepare(context);
    if (prepared_ && (!layout_ || width != wrapped_at_)) {
      layout_ = prepared_->Wrap(width, max_lines_);
      wrapped_at_ = width;
    }
  }

  const TextStyle style_;
  const int max_lines_;
  std::string text_;
  std::optional<ThemedColor> color_;  // The one of the app; without it, that of the theme.
  bool outdated_ = true;              // `prepared_` does not show `text_`.
  std::optional<PreparedText> prepared_;
  std::optional<TextLayout> layout_;
  std::optional<float> wrapped_at_;
  // Last, so that they stop before what they write to is destroyed.
  std::optional<Effect> text_effect_;
  std::optional<Effect> color_effect_;
};

}  // namespace

Element Text(Prop<std::string> text, TextOptions options) {
  return Element(std::make_unique<TextWidget>(std::move(text), std::move(options)));
}

}  // namespace mimikit
