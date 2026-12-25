#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "core/input.hpp"
#include "mimikit/shortcut.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/accessible_name.hpp"
#include "ui/root.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// The top of the layer of an open dialog. It covers the window, which it dims, and has the panel
// with its one child in the middle.
class DialogLayer : public Widget {
 public:
  // `options` must outlive the layer.
  DialogLayer(const DialogOptions& options, Element content)
      : Widget(Role::kDialog), options_(options) {
    Append(std::move(content).Take());
    name_.Start(*this, options.accessible_name);
  }

  void Describe(AccessibleNode& node) const override {
    node.name = name_.text().empty() ? options_.title.get() : name_.text();
    node.bounds = panel_;
    node.states.modal = true;
  }

  // Null beside the panel.
  Widget* HitTest(Point point) override {
    Widget* hit = Widget::HitTest(point);
    return hit == this && !Contains(panel_, point) ? nullptr : hit;
  }

  // Before the Escape of the dialog.
  std::span<const WindowShortcut> shortcuts() const override { return options_.shortcuts; }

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

  void OnPressOutside() override {
    if (options_.close_on_press_outside) {
      Close();
    }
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
    const float paddings = 2 * options_.padding;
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
    children()[0]->Arrange({.x = panel_.x + options_.padding,
                            .y = panel_.y + options_.padding,
                            .width = std::max(width - paddings, 0.0F),
                            .height = std::max(height - paddings, 0.0F)},
                           context);
  }

 private:
  // The user wants it closed, which the app may refuse.
  void Close() const {
    if (!options_.on_close || options_.on_close()) {
      options_.open.set(false);
    }
  }

  const DialogOptions& options_;  // Of the DialogWidget.
  Rect panel_{};
  AccessibleName name_;
};

// Stands where the app put the dialog, without taking room, and owns the layer while it is open.
class DialogWidget : public Widget {
 public:
  DialogWidget(DialogOptions options, std::function<Element()> builder)
      : Widget(Role::kGroup), options_(std::move(options)), builder_(std::move(builder)) {
    effect_.emplace([this] {
      const bool open = options_.open.get();
      const detail::UntrackedScope untracked;
      Show(open);
    });
  }

  bool transparent() const override { return true; }

 protected:
  void OnAttach(Root& root) override {
    if (layer_ != nullptr) {
      root.OpenLayer(*layer_, *this);
    }
  }

  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& /*context*/) override {
    return {};
  }

 private:
  void Show(bool open) {
    if (open == (layer_ != nullptr)) {
      return;
    }
    Root* const root = FindRoot();
    if (!open) {
      if (root != nullptr) {
        root->Detach(*layer_);
      }
      layer_.reset();
      return;
    }
    Element title = If([title = options_.title] { return !title.get().empty(); },
                       [title = options_.title] {
                         return Text(title, {.size = style::kDialogTitleSize, .weight = 600});
                       });
    // Growing, so that a Scroll in the content gets the height that is left.
    layer_ = std::make_unique<DialogLayer>(
      options_, Column({.gap = style::kDialogGap}, std::move(title), Grow(builder_())));
    if (root != nullptr) {
      root->OpenLayer(*layer_, *this);
    }
  }

  const DialogOptions options_;
  const std::function<Element()> builder_;
  std::unique_ptr<Widget> layer_;  // While open.
  // Last, so that it stops before what it uses is destroyed.
  std::optional<Effect> effect_;
};

}  // namespace

Element Dialog(DialogOptions options, std::function<Element()> builder) {
  return Element(std::make_unique<DialogWidget>(std::move(options), std::move(builder)));
}

}  // namespace mimikit
