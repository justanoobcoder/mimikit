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
  DialogLayer(const Signal<bool>& open, Prop<std::string> title, Prop<std::string> accessible_name,
              float padding, std::span<const WindowShortcut> shortcuts, Element content)
      : Widget(Role::kDialog),
        open_(open),
        title_(std::move(title)),
        padding_(padding),
        shortcuts_(shortcuts) {
    Append(std::move(content).Take());
    name_.Start(*this, std::move(accessible_name));
  }

  void Describe(AccessibleNode& node) const override {
    node.name = name_.text().empty() ? title_.get() : name_.text();
    node.bounds = panel_;
    node.states.modal = true;
  }

  // Null beside the panel.
  Widget* HitTest(Point point) override {
    Widget* hit = Widget::HitTest(point);
    return hit == this && !Contains(panel_, point) ? nullptr : hit;
  }

  // Before the Escape of the dialog.
  std::span<const WindowShortcut> shortcuts() const override { return shortcuts_; }

  bool OnKey(const KeyEvent& event) override {
    if (!event.pressed || event.key != Key::kEscape || HasCommandModifier(event.modifiers)) {
      return false;
    }
    // A held key does not go on to the dialog below.
    if (!event.repeated) {
      open_.set(false);
    }
    return true;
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
    const float paddings = 2 * padding_;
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
    children()[0]->Arrange({.x = panel_.x + padding_,
                            .y = panel_.y + padding_,
                            .width = std::max(width - paddings, 0.0F),
                            .height = std::max(height - paddings, 0.0F)},
                           context);
  }

 private:
  const Signal<bool> open_;
  const Prop<std::string> title_;
  const float padding_;
  const std::span<const WindowShortcut> shortcuts_;  // Of the DialogWidget.
  Rect panel_{};
  AccessibleName name_;
};

// Stands where the app put the dialog, without taking room, and owns the layer while it is open.
class DialogWidget : public Widget {
 public:
  DialogWidget(DialogOptions options, std::function<Element()> builder)
      : Widget(Role::kGroup),
        open_(std::move(options.open)),
        title_(std::move(options.title)),
        accessible_name_(std::move(options.accessible_name)),
        padding_(options.padding),
        shortcuts_(std::move(options.shortcuts)),
        builder_(std::move(builder)) {
    effect_.emplace([this] {
      const bool open = open_.get();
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
    Element title = If(
      [title = title_] { return !title.get().empty(); },
      [title = title_] { return Text(title, {.size = style::kDialogTitleSize, .weight = 600}); });
    // Growing, so that a Scroll in the content gets the height that is left.
    layer_ = std::make_unique<DialogLayer>(
      open_, title_, accessible_name_, padding_, shortcuts_,
      Column({.gap = style::kDialogGap}, std::move(title), Grow(builder_())));
    if (root != nullptr) {
      root->OpenLayer(*layer_, *this);
    }
  }

  const Signal<bool> open_;
  const Prop<std::string> title_;
  const Prop<std::string> accessible_name_;
  const float padding_;
  const std::vector<WindowShortcut> shortcuts_;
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
