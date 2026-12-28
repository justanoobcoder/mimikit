#include <chrono>
#include <memory>
#include <optional>
#include <utility>

#include "mimikit/element.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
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
      : OneChild(std::move(child), Role::kGroup), options_(std::move(options)) {}
  HoverAreaWidget(const HoverAreaWidget&) = delete;
  HoverAreaWidget& operator=(const HoverAreaWidget&) = delete;
  ~HoverAreaWidget() override {
    // Nobody tells it later, as the pointer may be elsewhere already.
    if (options_.idle_after && told_) {
      options_.hovered.set(false);
    }
  }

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
    if (options_.idle_after) {
      awake_until_ = Now() + *options_.idle_after;
    }
  }

  // Finds whether the pointer counts as over the child now.
  void Update() {
    Root* const root = FindRoot();
    if (root == nullptr) {
      return;
    }
    if (!options_.idle_after) {
      Tell(*root, point_.has_value());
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
    Tell(*root, busy_ || awake);
  }

  void Tell(Root& root, bool hovered) {
    if (hovered != told_) {
      told_ = hovered;
      // Not at once: this may be a Paint, which effects of the app must not run into.
      root.Post([signal = options_.hovered, hovered] { signal.set(hovered); });
    }
  }

  const HoverAreaOptions options_;
  std::optional<Point> point_;
  bool told_ = false;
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
