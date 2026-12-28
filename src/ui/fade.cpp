#include <chrono>
#include <memory>
#include <optional>
#include <utility>

#include "mimikit/element.hpp"
#include "mimikit/prop.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/follow.hpp"
#include "ui/painter.hpp"
#include "ui/transition.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

constexpr std::chrono::milliseconds kFadeTime{180};

// Its child leaves the tree as soon as it is no longer shown, so that nothing else needs to know of
// it, but keeps its place and is painted until it has faded.
class FadeWidget final : public Widget {
 public:
  FadeWidget(Prop<bool> shown, Element child)
      : Widget(Role::kGroup), kept_(std::move(child).Take()), child_(*kept_) {
    set_grow(child_.grow());
    if (child_.part()) {
      set_part(*child_.part());
    }
    Hold(child_);
    Follow(effect_, std::move(shown), [this](bool show) {
      const detail::UntrackedScope untracked;
      SetShown(show);
    });
  }

  float line_height() const override { return child_.line_height(); }
  Constraints limits() const override { return child_.limits(); }
  bool only_places() const override { return true; }

  void Paint(Painter& painter) override {
    if (opacity_.IsMoving(painter.now())) {
      RequestPaint();
    }
    PaintFaded(painter, child_, opacity_.At(painter.now()));
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    return child_.Measure(constraints, context);
  }
  float OnMinWidth(LayoutContext& context) override { return child_.MinWidth(context); }
  void OnArrange(LayoutContext& context) override { child_.Arrange(bounds(), context); }

 private:
  void SetShown(bool show) {
    if (show == (kept_ == nullptr)) {
      return;
    }
    const float target = show ? 1 : 0;
    if (FindRoot() != nullptr) {
      Slide(opacity_, target);
    } else {
      opacity_.Jump(target);
    }
    if (show) {
      Append(std::move(kept_));
    } else {
      kept_ = Remove(child_);
      Hold(child_);
    }
  }

  std::unique_ptr<Widget> kept_;  // The child while it is not in the tree, or else null.
  Widget& child_;
  Transition opacity_{kFadeTime};
  // Last, so that it stops before what it uses is destroyed.
  std::optional<Effect> effect_;
};

}  // namespace

Element Fade(Prop<bool> shown, Element child) {
  return Element(std::make_unique<FadeWidget>(std::move(shown), std::move(child)));
}

}  // namespace mimikit
