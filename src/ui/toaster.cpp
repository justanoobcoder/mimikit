#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <utility>

#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/one_child.hpp"
#include "ui/root.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

using std::chrono::milliseconds;

using ShownToast = Signal<std::shared_ptr<const ToastOptions>>;

// Returns what is in `toast`, the one that `toasts` shows.
Element ToastContent(const ToastHandle& toasts, const ToastOptions& toast) {
  if (toast.action.empty()) {
    return Text(toast.text);
  }
  return Row({.gap = style::kToastGap, .align = Align::kCenter}, Text(toast.text),
             Button({.label = toast.action, .on_click = [toasts] { toasts.Act(); }}));
}

// The panel of a toast, around its content.
class ToastPanel : public Widget {
 public:
  explicit ToastPanel(Element content) : Widget(Role::kNotification) {
    Append(std::move(content).Take());
  }

  bool keeps_focus() const override { return true; }

  void Paint(Painter& painter) override {
    const Theme& theme = painter.theme();
    painter.DrawRect({.rect = bounds(),
                      .radius = style::kToastShadowBlur,
                      .fill = theme.shadow,
                      .blur = style::kToastShadowBlur});
    painter.DrawRect({.rect = bounds(),
                      .radius = style::kToastRadius,
                      .fill = theme.surface,
                      .border_width = style::kBoxBorderWidth,
                      .border_color = theme.surface_border});
    Widget::Paint(painter);
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    constexpr float kPaddings = 2 * style::kToastPadding;
    const Size inside = children()[0]->Measure(
      {.max = {.width = std::max(constraints.max.width - kPaddings, 0.0F),
               .height = std::max(constraints.max.height - kPaddings, 0.0F)}},
      context);
    return {.width = inside.width + kPaddings, .height = inside.height + kPaddings};
  }

  void OnArrange(LayoutContext& context) override {
    constexpr float kPadding = style::kToastPadding;
    children()[0]->Arrange({.x = bounds().x + kPadding,
                            .y = bounds().y + kPadding,
                            .width = std::max(bounds().width - (2 * kPadding), 0.0F),
                            .height = std::max(bounds().height - (2 * kPadding), 0.0F)},
                           context);
  }
};

// Its first child, with the panel of a toast after it while there is one.
class ToasterWidget : public OneChild<Widget> {
 public:
  ToasterWidget(const ToastHandle& toasts, Element child)
      : OneChild(std::move(child), Role::kGroup), toasts_(toasts), shown_(toasts.shown()) {
    effect_.emplace([this] {
      std::shared_ptr<const ToastOptions> toast = shown_.get();
      const detail::UntrackedScope untracked;
      Show(std::move(toast));
    });
  }
  ToasterWidget(const ToasterWidget&) = delete;
  ToasterWidget& operator=(const ToasterWidget&) = delete;
  // The toast goes too, as its function may hold the handle, which would keep both forever. One
  // that was not shown here yet is for the next Toaster.
  ~ToasterWidget() override {
    effect_.reset();
    if (shown_.Peek() == toast_) {
      shown_.set(nullptr);
    }
  }

  bool only_places() const override { return true; }

  void OnUseChange() override {
    if (panel_ != nullptr && panel_->IsInUse() != in_use_) {
      RequestPaint();
    }
  }

  void Paint(Painter& painter) override {
    Widget::Paint(painter);
    if (panel_ == nullptr) {
      return;
    }
    in_use_ = panel_->IsInUse();
    if (in_use_) {
      hide_at_.reset();
    } else if (!hide_at_) {
      // A year is as good as forever, and cannot overflow.
      hide_at_ = painter.now() + std::min<milliseconds>(toast_->duration, std::chrono::years(1));
      RequestPaintAt(*hide_at_);
    } else if (painter.now() >= *hide_at_) {
      // Not at once: nothing may leave the tree while it is painted.
      FindRoot()->Post([shown = shown_, toast = toast_] {
        if (shown.Peek() == toast) {
          shown.set(nullptr);
        }
      });
    }
  }

 protected:
  void OnArrange(LayoutContext& context) override {
    OneChild::OnArrange(context);
    if (panel_ == nullptr) {
      return;
    }
    constexpr float kMargins = 2 * style::kToastMargin;
    const Size size = panel_->Measure(
      {.max = {.width = std::clamp(bounds().width - kMargins, 0.0F, style::kToastMaxWidth),
               .height = std::max(bounds().height - kMargins, 0.0F)}},
      context);
    panel_->Arrange({.x = bounds().x + ((bounds().width - size.width) / 2),
                     .y = bounds().y + bounds().height - style::kToastMargin - size.height,
                     .width = size.width,
                     .height = size.height},
                    context);
  }

 private:
  void Show(std::shared_ptr<const ToastOptions> toast) {
    if (panel_ != nullptr) {
      Remove(*std::exchange(panel_, nullptr));
    }
    toast_ = std::move(toast);
    hide_at_.reset();
    if (toast_ != nullptr) {
      auto panel = std::make_unique<ToastPanel>(ToastContent(toasts_, *toast_));
      panel_ = panel.get();
      Append(std::move(panel));
    }
    RequestLayout();
  }

  const ToastHandle toasts_;
  const ShownToast shown_;                     // Of `toasts_`.
  std::shared_ptr<const ToastOptions> toast_;  // The one in `panel_`.
  Widget* panel_ = nullptr;                    // The second child, while there is a toast.
  bool in_use_ = false;                        // As of the last Paint.
  // None while it is in use, or before it was painted.
  std::optional<std::chrono::steady_clock::time_point> hide_at_;
  // Last, so that it stops before what it uses is destroyed.
  std::optional<Effect> effect_;
};

}  // namespace

bool ToastHandle::Act() const {
  const std::shared_ptr<const ToastOptions> toast = shown_.Peek();
  if (toast == nullptr || toast->action.empty()) {
    return false;
  }
  shown_.set(nullptr);
  if (toast->on_action) {
    toast->on_action();
  }
  return true;
}

Element Toaster(const ToastHandle& toasts, Element child) {
  return Element(std::make_unique<ToasterWidget>(toasts, std::move(child)));
}

}  // namespace mimikit
