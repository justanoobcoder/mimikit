#include <chrono>
#include <memory>
#include <optional>
#include <utility>

#include "mimikit/element.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/late_signal.hpp"
#include "ui/one_child.hpp"
#include "ui/painter.hpp"
#include "ui/root.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// Its one child, which tells the app whether the pointer is over it.
class HoverAreaWidget final : public OneChild<Widget> {
 public:
  HoverAreaWidget(HoverAreaOptions options, Element child)
      : OneChild(std::move(child), Role::kGroup),
        hovered_(std::move(options.hovered), false),
        idle_after_(options.idle_after) {}

  bool only_places() const override { return true; }
  void OnPointerWithin(std::optional<Point> point) override {
    const bool moved = point != point_;
    point_ = point;
    if (moved && point) {
      StayAwake();
    } else if (moved) {
      awake_until_ = {};  // Which does not matter while it is busy.
    }
    Update();
  }
  void OnUseChange() override { Update(); }
  void Paint(Painter& painter) override {
    OneChild::Paint(painter);
    Update();  // Such as when a popup was closed, or it is time.
  }

 private:
  void StayAwake() {
    if (idle_after_) {
      awake_until_ = Now() + *idle_after_;
    }
  }

  // Finds whether the pointer counts as over the child now.
  void Update() {
    Root* const root = FindRoot();
    if (root == nullptr) {
      return;
    }
    if (!idle_after_) {
      hovered_.Tell(*root, point_.has_value());
      return;
    }
    const bool was_busy = std::exchange(busy_, root->IsBusy(*this));
    if (busy_ != was_busy) {
      // The pointer may have been elsewhere, such as in a menu. When that closes, it is here again
      // soon, or never.
      StayAwake();
    }
    const auto now = Now();
    const bool awake = now < awake_until_;
    // One frame at a time, however often the pointer moves until then.
    if (awake && !busy_ && wake_ <= now) {
      wake_ = awake_until_;
      RequestPaintAt(wake_);
    }
    hovered_.Tell(*root, busy_ || awake);
  }

  LateSignal<bool> hovered_;
  const std::optional<std::chrono::milliseconds> idle_after_;
  std::optional<Point> point_;
  // For `idle_after`.
  bool busy_ = false;
  std::chrono::steady_clock::time_point awake_until_{};
  std::chrono::steady_clock::time_point wake_{};  // Of the frame that was asked for last.
};

}  // namespace

Element HoverArea(const Signal<bool>& hovered, Element child) {
  return HoverArea({.hovered = hovered}, std::move(child));
}

Element HoverArea(HoverAreaOptions options, Element child) {
  return Element(std::make_unique<HoverAreaWidget>(std::move(options), std::move(child)));
}

}  // namespace mimikit
