#include <memory>
#include <optional>
#include <utility>

#include "mimikit/element.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/one_child.hpp"
#include "ui/root.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// Its one child, which tells the app whether the pointer is over it.
class HoverAreaWidget final : public OneChild<Widget> {
 public:
  HoverAreaWidget(const Signal<bool>& hovered, Element child)
      : OneChild(std::move(child), Role::kGroup), hovered_(hovered) {}

  bool only_places() const override { return true; }
  void OnPointerWithin(std::optional<Point> point) override {
    if (point.has_value() == within_) {
      return;
    }
    within_ = point.has_value();
    // Not at once: this may be a Paint, which effects of the app must not run into.
    if (Root* const root = FindRoot()) {
      root->Post([hovered = hovered_, within = within_] { hovered.set(within); });
    }
  }

 private:
  const Signal<bool> hovered_;
  bool within_ = false;
};

}  // namespace

Element HoverArea(const Signal<bool>& hovered, Element child) {
  return Element(std::make_unique<HoverAreaWidget>(hovered, std::move(child)));
}

}  // namespace mimikit
