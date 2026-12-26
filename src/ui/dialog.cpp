#include <algorithm>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <utility>

#include "core/input.hpp"
#include "mimikit/shortcut.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/accessible_name.hpp"
#include "ui/layer_owner.hpp"
#include "ui/root.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// The top of the layer of an open dialog. It covers the window, which it dims, and has the panel
// with its one child in the middle.
class DialogLayer : public Widget {
 public:
  DialogLayer(std::shared_ptr<const DialogOptions> options, Element content)
      : Widget(Role::kDialog), options_(std::move(options)) {
    Append(std::move(content).Take());
    name_.Start(*this, options_->accessible_name);
  }

  void Describe(AccessibleNode& node) const override {
    node.name = name_.text().empty() ? options_->title.get() : name_.text();
    node.bounds = panel_;
    node.states.modal = true;
  }

  // Null beside the panel.
  Widget* HitTest(Point point) override {
    Widget* hit = Widget::HitTest(point);
    return hit == this && !Contains(panel_, point) ? nullptr : hit;
  }

  // Before the Escape of the dialog.
  std::span<const WindowShortcut> shortcuts() const override { return options_->shortcuts; }

  bool OnKey(const KeyEvent& event) override {
    if (!event.pressed || event.key != Key::kEscape || HasCommandModifier(event.modifiers)) {
      return false;
    }
    // A held key does not go on to the dialog below.
    if (!event.repeated) {
      Close();
    }
    return true;
  }

  bool OnPressOutside() override {
    if (options_->close_on_press_outside) {
      Close();
    }
    return options_->close_on_press_outside;
  }

  void Paint(Painter& painter) override {
    const Theme& theme = painter.theme();
    painter.DrawRect({.rect = bounds(), .fill = theme.scrim});
    painter.DrawRect({.rect = panel_,
                      .radius = style::kDialogRadius,
                      .fill = theme.surface,
                      .border_width = style::kDialogBorderWidth,
                      .border_color = theme.surface_border});
    Widget::Paint(painter);
  }

 protected:
  // The size of the window, which the Root gives it.
  Size OnMeasure(const Constraints& constraints, LayoutContext& /*context*/) override {
    return constraints.max;
  }

  void OnArrange(LayoutContext& context) override {
    constexpr float kMargins = 2 * style::kDialogMargin;
    const float paddings = 2 * options_->padding;
    const Size most{.width = std::max(bounds().width - kMargins, 0.0F),
                    .height = std::max(bounds().height - kMargins, 0.0F)};
    // The height without a limit, so that a growing child does not fill the window.
    const Size wanted = children()[0]->Measure(
      {.max = {.width = std::max(most.width - paddings, 0.0F), .height = kUnbounded}}, context);
    const float width =
      std::min(std::max(wanted.width + paddings, style::kDialogMinWidth), most.width);
    const float height = std::min(wanted.height + paddings, most.height);
    panel_ = {.x = bounds().x + ((bounds().width - width) / 2),
              .y = bounds().y + ((bounds().height - height) / 2),
              .width = width,
              .height = height};
    children()[0]->Arrange({.x = panel_.x + options_->padding,
                            .y = panel_.y + options_->padding,
                            .width = std::max(width - paddings, 0.0F),
                            .height = std::max(height - paddings, 0.0F)},
                           context);
  }

 private:
  // The user wants it closed, which the app may refuse. The Root has ended a composition by then,
  // so that the app can look for what would be lost.
  void Close() const {
    if (!options_->on_close || options_->on_close()) {
      options_->open.set(false);
    }
  }

  const std::shared_ptr<const DialogOptions> options_;
  Rect panel_{};
  AccessibleName name_;
};

// Stands where the app put the dialog, without taking room, and owns the layer while it is open.
class DialogWidget : public LayerOwner<Widget> {
 public:
  DialogWidget(DialogOptions options, std::function<Element()> builder) : LayerOwner(Role::kGroup) {
    const Signal<bool> open = options.open;
    Start(open, LayerKind::kModal,
          [options = std::make_shared<const DialogOptions>(std::move(options)),
           builder = std::move(builder)] {
            Element title =
              If([title = options->title] { return !title.get().empty(); },
                 [title = options->title] {
                   return Text(title, {.size = style::kDialogTitleSize, .weight = 600});
                 });
            // Growing, so that a Scroll in the content gets the height that is left.
            return std::make_unique<DialogLayer>(
              options, Column({.gap = style::kDialogGap}, std::move(title), Grow(builder())));
          });
  }

  bool transparent() const override { return true; }

 protected:
  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& /*context*/) override {
    return {};
  }
};

}  // namespace

Element Dialog(DialogOptions options, std::function<Element()> builder) {
  return Element(std::make_unique<DialogWidget>(std::move(options), std::move(builder)));
}

}  // namespace mimikit
