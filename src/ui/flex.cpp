// Column, Row and Grow, and If and For, which place their children like a Column without a gap.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/follow.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

enum class Axis : uint8_t { kHorizontal, kVertical };

// How much longer than the room the children of a Row may be before they shrink, so that rounding
// shrinks nothing that fits.
constexpr float kTolerance = 1.0F / 64;

// A Column or a Row. The main axis is the one the children follow each other on.
class Flex : public Widget {
 public:
  Flex(Axis axis, FlexOptions options, std::vector<Element> children)
      : Widget(Role::kGroup), axis_(axis), options_(options) {
    for (Element& child : children) {
      Append(std::move(child).Take());
    }
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    const Solution solution = Solve(constraints.max, context);
    const float padding = 2 * options_.padding;
    return MakeSize(solution.main + padding, solution.cross + padding);
  }

  // A Row needs its children side by side, a Column as much as the widest of them.
  float OnMinWidth(LayoutContext& context) override {
    const std::vector<Widget*> list = LayoutChildren();
    float width = 0;
    for (Widget* child : list) {
      const float needed = child->MinWidth(context);
      width = axis_ == Axis::kHorizontal ? width + needed : std::max(width, needed);
    }
    if (axis_ == Axis::kHorizontal && !list.empty()) {
      width += options_.gap * static_cast<float>(list.size() - 1);
    }
    return width + (2 * options_.padding);
  }

  void OnArrange(LayoutContext& context) override {
    const Size size{.width = bounds().width, .height = bounds().height};
    const Solution solution = Solve(size, context);
    const float padding = 2 * options_.padding;
    const float inner_cross = std::max(Cross(size) - padding, 0.0F);
    float main = options_.padding +
                 Offset(options_.justify, std::max(Main(size) - padding - solution.main, 0.0F));
    for (size_t i = 0; i < solution.children.size(); ++i) {
      const float length = Main(solution.sizes[i]);
      float breadth = inner_cross;
      float cross = options_.padding;
      if (options_.align != Align::kStretch) {
        breadth = std::min(Cross(solution.sizes[i]), inner_cross);
        cross += Offset(options_.align, inner_cross - breadth);
      }
      const bool row = axis_ == Axis::kHorizontal;
      const Size child = MakeSize(length, breadth);
      solution.children[i]->Arrange({.x = bounds().x + (row ? main : cross),
                                     .y = bounds().y + (row ? cross : main),
                                     .width = child.width,
                                     .height = child.height},
                                    context);
      main += length + options_.gap;
    }
    for (const std::unique_ptr<Widget>& child : this->children()) {
      child->Enclose();
    }
  }

 private:
  struct Solution {
    std::vector<Widget*> children{};
    std::vector<Size> sizes{};  // Of each child.
    float main = 0;             // Of all children and the gaps.
    float cross = 0;            // Of the largest child.
  };

  // Returns how far to move something from the start when there is `space` to spare.
  template <typename Place>  // Align or Justify.
  static float Offset(Place place, float space) {
    if (place == Place::kCenter) {
      return space / 2;
    }
    return place == Place::kEnd ? space : 0;
  }

  float Main(Size size) const { return axis_ == Axis::kHorizontal ? size.width : size.height; }
  float Cross(Size size) const { return axis_ == Axis::kHorizontal ? size.height : size.width; }
  Size MakeSize(float main, float cross) const {
    return axis_ == Axis::kHorizontal ? Size{.width = main, .height = cross}
                                      : Size{.width = cross, .height = main};
  }

  // Adds what a Column or Row places for the children of `widget`.
  static void CollectPlaced(const Widget& widget, std::vector<Widget*>& list) {
    for (const std::unique_ptr<Widget>& child : widget.children()) {
      if (child->transparent()) {
        CollectPlaced(*child, list);
      } else {
        list.push_back(child.get());
      }
    }
  }

  // The widgets that this one places. Everything that lays out gets them from here.
  std::vector<Widget*> LayoutChildren() const {
    std::vector<Widget*> list;
    list.reserve(children().size());
    CollectPlaced(*this, list);
    return list;
  }

  // Takes from the children that do not grow what they are too wide for `room`, each in proportion
  // to how far it can shrink, and none below its smallest width. Returns the width of all of them.
  static float Shrink(const std::vector<Widget*>& list, std::vector<Size>& sizes, float room,
                      float max_height, LayoutContext& context) {
    std::vector<float> natural(list.size());
    std::vector<float> smallest(list.size());
    float total = 0;
    float slack = 0;  // What all of them can give up.
    for (size_t i = 0; i < list.size(); ++i) {
      if (list[i]->grow() > 0) {
        continue;
      }
      // Wider than the room for text that wrapped in it. A widget that fills what it is offered
      // says less without a limit, and keeps the room as its width.
      const Constraints unbounded{.max = {.width = kUnbounded, .height = max_height}};
      natural[i] = std::max(sizes[i].width, list[i]->Measure(unbounded, context).width);
      smallest[i] = std::min(list[i]->MinWidth(context), natural[i]);
      total += natural[i];
      slack += natural[i] - smallest[i];
    }
    const float part = slack > 0 ? std::min((total - room) / slack, 1.0F) : 1;
    float used = 0;
    for (size_t i = 0; i < list.size(); ++i) {
      if (list[i]->grow() > 0) {
        continue;
      }
      const float width = natural[i] - ((natural[i] - smallest[i]) * part);
      sizes[i] = list[i]->Measure(
        {.min = {.width = width}, .max = {.width = width, .height = max_height}}, context);
      used += width;
    }
    return used;
  }

  // Divides `free` among the growing children by their factors, but gives none less than its
  // entry in `smallest`. Returns the length of each child, 0 for those that do not grow.
  static std::vector<float> Share(const std::vector<Widget*>& list,
                                  const std::vector<float>& smallest, float free) {
    std::vector<float> shares(list.size());
    std::vector<bool> held(list.size());  // At its smallest.
    float factors = 0;
    for (const Widget* child : list) {
      factors += std::max(child->grow(), 0.0F);
    }
    // One that is held leaves less to the others, which may hold another one.
    for (bool again = true; again;) {
      again = false;
      for (size_t i = 0; i < list.size(); ++i) {
        const float grow = list[i]->grow();
        if (grow > 0 && !held[i] && smallest[i] > std::max(free, 0.0F) * grow / factors) {
          shares[i] = smallest[i];
          held[i] = true;
          free -= smallest[i];
          factors -= grow;
          again = true;
        }
      }
    }
    for (size_t i = 0; i < list.size(); ++i) {
      if (list[i]->grow() > 0 && !held[i]) {
        shares[i] = std::max(free, 0.0F) * list[i]->grow() / factors;
      }
    }
    return shares;
  }

  // Sizes the children for a widget of at most `max`.
  Solution Solve(Size max, LayoutContext& context) const {
    Solution solution{.children = LayoutChildren()};
    const std::vector<Widget*>& list = solution.children;
    solution.sizes.resize(list.size());
    const float padding = 2 * options_.padding;
    // Both stay infinite if they are.
    const float max_main = std::max(Main(max) - padding, 0.0F);
    const float max_cross = std::max(Cross(max) - padding, 0.0F);
    const float gaps = list.empty() ? 0 : options_.gap * static_cast<float>(list.size() - 1);

    const bool row = axis_ == Axis::kHorizontal;
    const bool bounded = std::isfinite(max_main);
    // What the children can have, without the gaps. Infinite without a bound.
    const float room = std::max(max_main - gaps, 0.0F);

    float fixed = 0;
    float factors = 0;
    for (size_t i = 0; i < list.size(); ++i) {
      if (list[i]->grow() > 0) {
        factors += list[i]->grow();
        continue;
      }
      // A Column lets a child be as high as it likes; a Row offers each one all its room.
      const float limit = row ? room : kUnbounded;
      solution.sizes[i] = list[i]->Measure({.max = MakeSize(limit, max_cross)}, context);
      fixed += Main(solution.sizes[i]);
    }

    // In a Row, the smallest widths of the growing children, which they are not made narrower than.
    std::vector<float> smallest(list.size());
    float held = 0;  // Their sum.
    if (row && bounded) {
      for (size_t i = 0; i < list.size(); ++i) {
        if (list[i]->grow() > 0) {
          smallest[i] = list[i]->MinWidth(context);
          held += smallest[i];
        }
      }
      if (fixed + held > room + kTolerance) {
        fixed = Shrink(list, solution.sizes, room - held, max_cross, context);
      }
    }

    const float free = std::max(room - fixed, 0.0F);
    const std::vector<float> shares = Share(list, smallest, free);
    float unit = 0;  // Without a bound: the length for a factor of 1 that fits every child.
    for (size_t i = 0; i < list.size(); ++i) {
      const float grow = list[i]->grow();
      if (grow <= 0) {
        continue;
      }
      Constraints constraints{.max = MakeSize(kUnbounded, max_cross)};
      if (bounded) {
        constraints = {.min = MakeSize(shares[i], 0), .max = MakeSize(shares[i], max_cross)};
      }
      solution.sizes[i] = list[i]->Measure(constraints, context);
      unit = std::max(unit, Main(solution.sizes[i]) / grow);
    }

    for (const Size size : solution.sizes) {
      solution.cross = std::max(solution.cross, Cross(size));
    }
    // Long enough that arranging in this length gives each growing child at least what it needs.
    solution.main = fixed + gaps + (bounded && factors > 0 ? std::max(free, held) : unit * factors);
    return solution;
  }

  const Axis axis_;
  const FlexOptions options_;
};

// A widget that a Column or Row sees through. Anywhere else it is a Column without a gap.
class Transparent : public Flex {
 public:
  Transparent() : Flex(Axis::kVertical, {}, {}) {}

  bool transparent() const override { return true; }
};

class IfWidget : public Transparent {
 public:
  IfWidget(Prop<bool> condition, std::function<Element()> builder) : builder_(std::move(builder)) {
    Follow(effect_, std::move(condition), [this](bool shown) { Show(shown); });
  }

 private:
  void Show(bool shown) {
    if (shown != children().empty()) {
      return;
    }
    if (shown) {
      Append(Untracked(builder_).Take());
    } else {
      // Destroyed here, once it is out of the tree.
      Remove(*children()[0]);
    }
  }

  const std::function<Element()> builder_;
  // Last, so that it stops before what it uses is destroyed.
  std::optional<Effect> effect_;
};

class ForWidget : public Transparent {
 public:
  explicit ForWidget(std::unique_ptr<detail::KeyedRows> rows) : rows_(std::move(rows)) {
    if (rows_->is_constant()) {
      Sync();
    } else {
      effect_.emplace([this] { Sync(); });
    }
  }

 private:
  // Makes the children follow the items. The rows are the children, in the same order.
  void Sync() {
    const std::vector<size_t> from = rows_->Update();
    const size_t old_count = children().size();
    std::vector<std::unique_ptr<Widget>> added;
    std::vector<size_t> order;
    order.reserve(from.size());
    const detail::UntrackedScope untracked;
    for (size_t i = 0; i < from.size(); ++i) {
      if (from[i] == detail::kNewRow) {
        order.push_back(old_count + added.size());
        added.push_back(rows_->Build(i).Take());
      } else {
        order.push_back(from[i]);
      }
    }
    // The rows that are gone are destroyed here, once they are out of the tree.
    SetChildren(std::move(added), order);
  }

  const std::unique_ptr<detail::KeyedRows> rows_;
  // Last, so that it stops before what it uses is destroyed.
  std::optional<Effect> effect_;
};

}  // namespace

namespace detail {

Element MakeColumn(FlexOptions options, std::vector<Element> children) {
  return Element(std::make_unique<Flex>(Axis::kVertical, options, std::move(children)));
}

Element MakeRow(FlexOptions options, std::vector<Element> children) {
  return Element(std::make_unique<Flex>(Axis::kHorizontal, options, std::move(children)));
}

Element MakeFor(std::unique_ptr<KeyedRows> rows) {
  return Element(std::make_unique<ForWidget>(std::move(rows)));
}

}  // namespace detail

Element If(Prop<bool> condition, std::function<Element()> builder) {
  return Element(std::make_unique<IfWidget>(std::move(condition), std::move(builder)));
}

Element Grow(Element element, float factor) {
  std::unique_ptr<Widget> widget = std::move(element).Take();
  widget->set_grow(factor);
  return Element(std::move(widget));
}

}  // namespace mimikit
