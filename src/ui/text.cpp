#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "text/text_layout.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

class TextWidget : public Widget {
 public:
  TextWidget(Prop<std::string> text, TextOptions options)
      : Widget(Role::kText),
        style_{.font = {.weight = options.weight},
               .size = options.size.value_or(style::kTextSize)} {
    // The effects only store what they read: the text is shaped when it is laid out.
    if (text.is_constant()) {
      text_ = text.get();
    } else {
      text_effect_.emplace([this, text = std::move(text)] { SetText(text.get()); });
    }
    Prop<Color> color = std::move(options.color).value_or(style::kTextColor);
    if (color.is_constant()) {
      color_ = color.get();
    } else {
      color_effect_.emplace([this, color = std::move(color)] { SetColor(color.get()); });
    }
  }

  void Paint(Painter& painter) override {
    if (layout_) {
      painter.DrawText(*layout_, {.x = bounds().x, .y = bounds().y}, color_);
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

  void SetColor(Color color) {
    if (color == color_) {
      return;
    }
    color_ = color;
    RequestPaint();
  }

  // Makes `layout_` the text wrapped at `width`. Leaves it empty if the text cannot be shaped.
  void Wrap(std::optional<float> width, LayoutContext& context) {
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
    if (prepared_ && (!layout_ || width != wrapped_at_)) {
      layout_ = prepared_->Wrap(width);
      wrapped_at_ = width;
    }
  }

  const TextStyle style_;
  std::string text_;
  Color color_{};
  bool outdated_ = true;  // `prepared_` does not show `text_`.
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
