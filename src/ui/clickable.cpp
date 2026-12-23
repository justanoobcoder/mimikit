#include <functional>
#include <memory>
#include <utility>

#include "mimikit/widgets.hpp"
#include "ui/one_child.hpp"
#include "ui/pressable.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

class ClickableWidget final : public OneChild<Pressable> {
 public:
  ClickableWidget(ClickableOptions options, Element child)
      : OneChild(std::move(child), Role::kButton, std::move(options.disabled)),
        on_click_(std::move(options.on_click)) {}

  void Paint(Painter& painter) override {
    const Theme& theme = painter.theme();
    const State state = look().state;
    if (look().ring || state == State::kHovered || state == State::kPressed) {
      RoundedRect rect{.rect = bounds(),
                       .radius = style::kButtonRadius,
                       .border_width = look().ring ? style::kRingWidth : 0,
                       .border_color = theme.ring};
      if (state == State::kHovered) {
        rect.fill = theme.button_hovered;
      } else if (state == State::kPressed) {
        rect.fill = theme.button_pressed;
      }
      painter.DrawRect(rect);
    }
    const Color outer = painter.text_color();
    if (state == State::kDisabled) {
      painter.set_text_color(theme.disabled_text);
    }
    Widget::Paint(painter);
    painter.set_text_color(outer);
  }

 protected:
  void OnClick() override {
    if (on_click_) {
      on_click_();
    }
  }
  bool clicks_on_enter() const override { return true; }

 private:
  const std::function<void()> on_click_;
};

}  // namespace

Element Clickable(ClickableOptions options, Element child) {
  return Element(std::make_unique<ClickableWidget>(std::move(options), std::move(child)));
}

}  // namespace mimikit
