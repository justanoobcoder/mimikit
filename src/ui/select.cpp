#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/list_view.hpp"
#include "ui/pressable.hpp"
#include "ui/style.hpp"
#include "ui/type_ahead.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

struct Option {
  int index = 0;
  std::string text{};

  bool operator==(const Option&) const = default;
};

Element OptionRow(const Signal<Option>& option) {
  return Column({.padding = style::kOptionPadding}, Text([option] { return option.get().text; }));
}

// The inside of the popup.
class PopupPanel : public Widget {
 public:
  PopupPanel(Element content, const Signal<bool>& open) : Widget(Role::kGroup), open_(open) {
    Append(std::move(content).Take());
  }

  bool OnKey(const KeyEvent& event) override {
    if (event.key != Key::kEscape || !event.pressed) {
      return false;
    }
    open_.set(false);
    return true;
  }

  void Paint(Painter& painter) override {
    painter.DrawRect({.rect = bounds(),
                      .radius = style::kFieldRadius,
                      .fill = painter.theme().surface,
                      .border_width = style::kFieldBorderWidth,
                      .border_color = painter.theme().surface_border});
    Widget::Paint(painter);
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& /*context*/) override {
    return constraints.max;
  }

  void OnArrange(LayoutContext& context) override {
    constexpr float kAround = style::kPopupPadding;
    children()[0]->Arrange({.x = bounds().x + kAround,
                            .y = bounds().y + kAround,
                            .width = std::max(bounds().width - (2 * kAround), 0.0F),
                            .height = std::max(bounds().height - (2 * kAround), 0.0F)},
                           context);
  }

 private:
  const Signal<bool> open_;
};

class SelectWidget : public Pressable {
 public:
  explicit SelectWidget(SelectOptions options)
      : Pressable(Role::kSelect, std::move(options.disabled)),
        items_(std::move(options.items)),
        selected_(std::move(options.selected)) {
    Append(
      Text([items = items_, selected = selected_, placeholder = std::move(options.placeholder)] {
        std::vector<std::string> texts = items.get();
        const int index = selected.get();
        return Holds(texts, index) ? std::move(texts[static_cast<size_t>(index)])
                                   : placeholder.get();
      }).Take());
    chosen_effect_.emplace([this] {
      const std::vector<std::string> items = items_.get();
      count_ = static_cast<int>(items.size());
      chosen_ = Holds(items, selected_.get());
      RequestPaint();
    });
    open_effect_.emplace([this] {
      if (!open_.get()) {
        ClosePopup();
      }
    });
  }

  bool OnKey(const KeyEvent& event) override {
    const auto now = std::chrono::steady_clock::now();
    // A Space that is typed does not reach Pressable, so that its release does not click either.
    if (event.pressed && type_ahead_.Takes(event.text, now)) {
      Type(event.text, now);
      return true;
    }
    if ((event.key != Key::kUp && event.key != Key::kDown) || HasCommandModifier(event.modifiers)) {
      return Pressable::OnKey(event);
    }
    if (event.pressed && count_ > 0) {
      const int last = count_ - 1;
      const int now = selected_.Peek();
      const bool down = event.key == Key::kDown;
      if (now < 0 || now > last) {
        selected_.set(down ? 0 : last);
      } else {
        selected_.set(std::clamp(now + (down ? 1 : -1), 0, last));
      }
    }
    return true;
  }

  void OnPopupClosed() override { open_.set(false); }

  void Paint(Painter& painter) override {
    const Theme& theme = painter.theme();
    const bool disabled = look().state == State::kDisabled;
    const bool pointed = look().state == State::kHovered || look().state == State::kPressed;
    const Color fill = disabled ? theme.button_disabled : theme.field;
    painter.DrawRect({.rect = bounds(),
                      .radius = style::kFieldRadius,
                      .fill = pointed ? theme.hovered_row : fill,
                      .border_width = look().ring ? style::kRingWidth : style::kFieldBorderWidth,
                      .border_color = look().ring ? theme.ring : theme.field_border});

    const Color text = disabled ? theme.disabled_text : theme.text;
    const Color outer = painter.text_color();
    painter.set_text_color(chosen_ || disabled ? text : theme.placeholder);
    painter.PushClip(TextBox(), {});
    Widget::Paint(painter);
    painter.PopClip();
    painter.set_text_color(outer);

    // An arrow that points down.
    const Point tip{.x = bounds().x + bounds().width - style::kFieldPaddingX - style::kArrowSize,
                    .y = bounds().y + ((bounds().height + style::kArrowSize) / 2)};
    for (const float side : {-style::kArrowSize, style::kArrowSize}) {
      painter.DrawStroke({.from = {.x = tip.x + side, .y = tip.y - style::kArrowSize},
                          .to = tip,
                          .width = style::kArrowWidth,
                          .color = text});
    }
  }

 protected:
  void OnClick() override {
    LayoutContext context{.shaper = *shaper()};  // There is one, as the click came through a Root.
    const Size size = PopupSize(context);
    open_.set(true);
    OpenPopup(size, MakeContent());
  }
  bool clicks_on_enter() const override { return true; }

  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& context) override {
    return {.width = style::kFieldWidth,
            .height = MeasureText(context).height + (2 * style::kFieldPaddingY)};
  }

  // One line of text, cut off at the arrow.
  void OnArrange(LayoutContext& context) override {
    const Size text = MeasureText(context);
    const Rect box = TextBox();
    children()[0]->Arrange({.x = box.x,
                            .y = box.y + ((box.height - text.height) / 2),
                            .width = text.width,
                            .height = text.height},
                           context);
  }

 private:
  static bool Holds(const std::vector<std::string>& items, int index) {
    return index >= 0 && std::cmp_less(index, items.size());
  }

  // Chooses the item that what is typed leads to.
  void Type(const std::string& text, TypeAhead::TimePoint now) {
    const std::vector<std::string> items = items_.get();
    const int chosen = selected_.Peek();
    const std::optional<size_t> current =
      Holds(items, chosen) ? std::optional(static_cast<size_t>(chosen)) : std::nullopt;
    const auto text_of = [&items](size_t index) { return items[index]; };
    if (const auto found = type_ahead_.Type(text, now, items.size(), text_of, current)) {
      selected_.set(static_cast<int>(*found));
    }
  }

  Size MeasureText(LayoutContext& context) const { return children()[0]->Measure({}, context); }

  Rect TextBox() const {
    const float arrow = (2 * style::kArrowSize) + style::kFieldPaddingX;
    return {.x = bounds().x + style::kFieldPaddingX,
            .y = bounds().y,
            .width = std::max(bounds().width - (2 * style::kFieldPaddingX) - arrow, 0.0F),
            .height = bounds().height};
  }

  // As wide as this widget, and as high as the items, up to a limit.
  Size PopupSize(LayoutContext& context) const {
    const float around = 2 * style::kPopupPadding;
    const float width = std::ceil(bounds().width);
    const float inside = std::max(width - around, 0.0F);
    float height = 0;
    int index = 0;
    for (std::string& text : items_.get()) {
      const Signal<Option> option({.index = index++, .text = std::move(text)});
      height +=
        OptionRow(option)
          .Take()
          ->Measure({.min = {.width = inside}, .max = {.width = inside, .height = kUnbounded}},
                    context)
          .height;
      if (height + around > style::kPopupMaxHeight) {
        break;
      }
    }
    return {.width = width, .height = std::ceil(std::min(height + around, style::kPopupMaxHeight))};
  }

  // Refers to signals only, as it may outlive this widget.
  Element MakeContent() const {
    const Prop<std::vector<Option>> options([items = items_] {
      std::vector<Option> list;
      for (std::string& text : items.get()) {
        list.push_back({.index = static_cast<int>(list.size()), .text = std::move(text)});
      }
      return list;
    });
    const Signal<std::optional<int>> highlighted(selected_.Peek());
    using Rows = detail::LazyRows<Option, int Option::*, decltype(&OptionRow)>;
    auto rows = std::make_unique<Rows>(
      options, &Option::index, &OptionRow,
      ListOptions<Option, int>{.selected = highlighted,
                               .on_activate =
                                 [selected = selected_, open = open_](const int& index) {
                                   selected.set(index);
                                   open.set(false);
                                 },
                               .text = [](const Option& option) { return option.text; }});
    return Element(std::make_unique<PopupPanel>(MakeMenu(std::move(rows)), open_));
  }

  const Prop<std::vector<std::string>> items_;
  const Signal<int> selected_;
  const Signal<bool> open_{false};  // Set to false to close the popup.
  int count_ = 0;                   // Of the items.
  bool chosen_ = false;             // Shows an item and not the placeholder.
  TypeAhead type_ahead_;
  // Last, so that they stop before what they use is destroyed.
  std::optional<Effect> chosen_effect_;
  std::optional<Effect> open_effect_;
};

}  // namespace

Element Select(SelectOptions options) {
  return Element(std::make_unique<SelectWidget>(std::move(options)));
}

}  // namespace mimikit
