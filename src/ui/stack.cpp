// Stack, which places its children on top of each other.

#include <algorithm>
#include <cmath>
#include <memory>
#include <ranges>
#include <utility>
#include <vector>

#include "mimikit/widgets.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// The part of a side of the Stack that a child takes.
struct Span {
  float start = 0;
  float length = 0;
};

// Places what wants to be `wanted` long in `room`.
Span Place(Align align, float wanted, float room) {
  if (align == Align::kStretch) {
    return {.length = room};
  }
  const float length = std::min(wanted, room);
  const float rest = room - length;
  if (align == Align::kCenter) {
    return {.start = rest / 2, .length = length};
  }
  return {.start = align == Align::kEnd ? rest : 0, .length = length};
}

class StackWidget final : public Widget {
 public:
  StackWidget(StackOptions options, std::vector<Element> children)
      : Widget(Role::kGroup), options_(options) {
    for (Element& child : children) {
      Append(std::move(child).Take());
    }
  }

  bool only_places() const override { return true; }

  Widget* HitTest(Point point) override {
    for (Widget* child : std::views::reverse(PlacedChildren())) {
      Widget* hit = child->HitTest(point);
      if (hit != nullptr && !LetsThrough(*hit)) {
        return hit;
      }
    }
    return Contains(bounds(), point) ? this : nullptr;
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    Size size;
    for (Widget* child : PlacedChildren()) {
      const Size wanted =
        child->Measure(child->WithPart({.max = constraints.max}, context), context);
      const bool part = child->part() && std::isfinite(constraints.max.width);
      size.width = std::max(size.width, part ? constraints.max.width : wanted.width);
      size.height = std::max(size.height, wanted.height);
    }
    return size;
  }

  float OnMinWidth(LayoutContext& context) override {
    float width = 0;
    for (Widget* child : PlacedChildren()) {
      width = std::max(width, child->MinWidth(context));
    }
    return width;
  }

  void OnArrange(LayoutContext& context) override {
    const Size room{.width = bounds().width, .height = bounds().height};
    for (Widget* child : PlacedChildren()) {
      const Size wanted = child->Measure(child->WithPart({.max = room}, context), context);
      Span across = Place(options_.horizontal, wanted.width, room.width);
      if (child->part() && options_.horizontal == Align::kStretch) {
        across.length = wanted.width;
      }
      const Span down = Place(options_.vertical, wanted.height, room.height);
      child->Arrange({.x = bounds().x + across.start,
                      .y = bounds().y + down.start,
                      .width = across.length,
                      .height = down.length},
                     context);
    }
    for (const std::unique_ptr<Widget>& child : children()) {
      child->Enclose();
    }
  }

 private:
  // Whether `hit`, which is below this widget, and all between them only place others.
  bool LetsThrough(const Widget& hit) const {
    for (const Widget* widget = &hit; widget != this; widget = widget->parent()) {
      if (!widget->only_places()) {
        return false;
      }
    }
    return true;
  }

  const StackOptions options_;
};

}  // namespace

Element Stack(StackOptions options, std::vector<Element> children) {
  return Element(std::make_unique<StackWidget>(options, std::move(children)));
}

}  // namespace mimikit
