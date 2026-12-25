// Column, Row, Grow and Percent, and If and For, which place their children like a Column without a
// gap.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/follow.hpp"
#include "ui/keyed_rows.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// A Column or a Row. The main axis is the one the children follow each other on.
class Flex : public Widget {
 public:
  Flex(Axis axis, FlexOptions options, std::vector<Element> children)
      : Widget(Role::kGroup), axis_(axis), options_(options) {
    for (Element& child : children) {
      Append(std::move(child).Take());
    }
  }

  bool only_places() const override { return true; }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    const Solution solution = Solve(constraints.max, context);
    const float padding = 2 * options_.padding;
    Size size = MakeSize(solution.main + padding, solution.cross + padding);
    // Else those that take a part of the width, or grow, would get less of it once it is arranged.
    if (std::isfinite(constraints.max.width) &&
        std::ranges::any_of(solution.children, [this](const Widget* child) {
          return child->part() || (axis_ == Axis::kHorizontal && child->grow() > 0);
        })) {
      size.width = std::max(size.width, constraints.max.width);
    }
    return size;
  }

  // A Row needs its children side by side, a Column as much as the widest of them.
  float OnMinWidth(LayoutContext& context) override {
    const std::vector<Widget*> list = PlacedChildren();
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
      if (options_.align != Align::kStretch ||
          (axis_ == Axis::kVertical && solution.children[i]->part())) {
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
      natural[i] = sizes[i].width;
      if (!list[i]->part()) {
        natural[i] = std::max(natural[i], list[i]->Measure(unbounded, context).width);
      }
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
  // entry in `smallest` or more than its limit. Returns the length of each child, 0 for those that
  // do not grow.
  std::vector<float> Share(const std::vector<Widget*>& list, const std::vector<float>& smallest,
                           float free) const {
    std::vector<float> shares(list.size());
    std::vector<size_t> open;  // Those whose share is not settled yet.
    float factors = 0;
    for (size_t i = 0; i < list.size(); ++i) {
      if (list[i]->grow() > 0) {
        open.push_back(i);
        factors += list[i]->grow();
      }
    }
    // One that is held at a limit leaves less or more to the others, which may hold another one.
    // Only those are settled in a round that the sum of all changes speaks for, as what these take
    // or leave can free the others from their limits.
    while (!open.empty()) {
      float change = 0;
      for (const size_t i : open) {
        const float share = std::max(free, 0.0F) * list[i]->grow() / factors;
        shares[i] = std::max(std::min(share, Main(list[i]->limits().max)), smallest[i]);
        change += shares[i] - share;
      }
      const float round = free;
      const float all = factors;
      std::erase_if(open, [&](size_t i) {
        const float held = shares[i] - (std::max(round, 0.0F) * list[i]->grow() / all);
        if (change > 0 ? held <= 0 : change < 0 && held >= 0) {
          return false;
        }
        free -= shares[i];
        factors -= list[i]->grow();
        return true;
      });
    }
    return shares;
  }

  // Measures `child`, which has the width of its part() if there is a width to take that of.
  Size MeasureChild(Widget& child, Constraints constraints, LayoutContext& context) const {
    const bool grows = axis_ == Axis::kHorizontal && child.grow() > 0;
    return child.Measure(grows ? constraints : child.WithPart(constraints, context), context);
  }

  // Sizes the children for a widget of at most `max`.
  Solution Solve(Size max, LayoutContext& context) const {
    Solution solution{.children = PlacedChildren()};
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
      solution.sizes[i] = MeasureChild(*list[i], {.max = MakeSize(limit, max_cross)}, context);
      fixed += Main(solution.sizes[i]);
    }

    // The smallest lengths of the growing children, which they are not made shorter than.
    std::vector<float> smallest(list.size());
    float held = 0;  // Their sum.
    if (bounded) {
      for (size_t i = 0; i < list.size(); ++i) {
        if (list[i]->grow() > 0) {
          smallest[i] = row ? list[i]->MinWidth(context) : list[i]->limits().min.height;
          held += smallest[i];
        }
      }
      if (row && fixed + held > room + style::kFitTolerance) {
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
      solution.sizes[i] = MeasureChild(*list[i], constraints, context);
      unit = std::max(unit, Main(solution.sizes[i]) / grow);
    }

    for (const Size size : solution.sizes) {
      solution.cross = std::max(solution.cross, Cross(size));
    }
    solution.main = fixed + gaps;
    if (bounded) {
      const float filled = std::max(free, held);
      const float grown = std::accumulate(shares.begin(), shares.end(), 0.0F);
      // Less than the room if all of them are at their limits.
      solution.main += grown + style::kFitTolerance < filled ? grown : filled;
    } else {
      // Long enough that arranging in this length gives each growing child at least what it needs.
      solution.main += unit * factors;
    }
    return solution;
  }

  const Axis axis_;
  const FlexOptions options_;
};

// A widget that a Column, Row or Stack sees through. Anywhere else it is a Column without a gap.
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
    const detail::UntrackedScope untracked;
    RowOrder rows = BuildRows(*rows_, from, children().size());
    // The rows that are gone are destroyed here, once they are out of the tree.
    SetChildren(std::move(rows.added), rows.order);
  }

  const std::unique_ptr<detail::KeyedRows> rows_;
  // Last, so that it stops before what it uses is destroyed.
  std::optional<Effect> effect_;
};

}  // namespace

namespace detail {

Element MakeFor(std::unique_ptr<KeyedRows> rows) {
  return Element(std::make_unique<ForWidget>(std::move(rows)));
}

}  // namespace detail

Element Column(FlexOptions options, std::vector<Element> children) {
  return Element(std::make_unique<Flex>(Axis::kVertical, options, std::move(children)));
}

Element Row(FlexOptions options, std::vector<Element> children) {
  return Element(std::make_unique<Flex>(Axis::kHorizontal, options, std::move(children)));
}

Element If(Prop<bool> condition, std::function<Element()> builder) {
  return Element(std::make_unique<IfWidget>(std::move(condition), std::move(builder)));
}

Element Grow(Element element, float factor) {
  std::unique_ptr<Widget> widget = std::move(element).Take();
  widget->set_grow(factor);
  return Element(std::move(widget));
}

Element Percent(Element element, float percent) {
  std::unique_ptr<Widget> widget = std::move(element).Take();
  widget->set_part(percent / 100);
  return Element(std::move(widget));
}

}  // namespace mimikit
