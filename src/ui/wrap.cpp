// Wrap, which places its children in lines as words are in a text.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "mimikit/widgets.hpp"
#include "ui/align.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

float JustifyOffset(Justify justify, float space) {
  if (justify == Justify::kCenter) {
    return space / 2;
  }
  return justify == Justify::kEnd ? space : 0;
}

class WrapWidget final : public Widget {
 public:
  WrapWidget(WrapOptions options, std::vector<Element> children)
      : Widget(Role::kGroup), options_(options) {
    for (Element& child : children) {
      Append(std::move(child).Take());
    }
  }

  bool only_places() const override { return true; }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    const std::vector<Widget*> list = PlacedChildren();
    const float padding = 2 * options_.padding;
    Size size;
    for (const Line& line : Break(list, constraints.max.width - padding, context)) {
      size.width = std::max(size.width, line.width);
      size.height = line.top + line.height;
    }
    size.width += padding;
    size.height += padding;
    // Else the children that take a part of the width would get less of it once it is arranged.
    if (std::isfinite(constraints.max.width) &&
        std::ranges::any_of(list, [](const Widget* child) { return child->part().has_value(); })) {
      size.width = std::max(size.width, constraints.max.width);
    }
    return size;
  }

  // With one child in each line.
  float OnMinWidth(LayoutContext& context) override {
    float width = 0;
    for (Widget* child : PlacedChildren()) {
      width = std::max(width, child->MinWidth(context));
    }
    return width + (2 * options_.padding);
  }

  void OnArrange(LayoutContext& context) override {
    const std::vector<Widget*> list = PlacedChildren();
    const float room = std::max(bounds().width - (2 * options_.padding), 0.0F);
    std::size_t next = 0;
    for (const Line& line : Break(list, room, context)) {
      float x = bounds().x + options_.padding +
                JustifyOffset(options_.justify, std::max(room - line.width, 0.0F));
      for (const Size size : line.sizes) {
        const Span down = PlaceIn(options_.align, size.height, line.height);
        list[next]->Arrange({.x = x,
                             .y = bounds().y + options_.padding + line.top + down.start,
                             .width = size.width,
                             .height = down.length},
                            context);
        x += size.width + options_.gap;
        ++next;
      }
    }
    for (const std::unique_ptr<Widget>& child : children()) {
      child->Enclose();
    }
  }

 private:
  struct Line {
    std::vector<Size> sizes{};  // Of its children.
    float width = 0;            // Of the children and the gaps.
    float top = 0;              // Below that of the first line.
    float height = 0;
  };

  // Returns the lines that `list` takes in a width of `room`.
  std::vector<Line> Break(const std::vector<Widget*>& list, float room,
                          LayoutContext& context) const {
    room = std::max(room, 0.0F);
    const float line_gap = options_.line_gap.value_or(options_.gap);
    std::vector<Line> lines;
    for (Widget* child : list) {
      const Constraints offered{.max = {.width = room, .height = kUnbounded}};
      const Size size = child->Measure(child->WithPart(offered, context), context);
      const bool fits = !lines.empty() && lines.back().width + options_.gap + size.width <=
                                            room + style::kFitTolerance;
      if (!fits) {
        const float top = lines.empty() ? 0 : lines.back().top + lines.back().height + line_gap;
        lines.push_back({.top = top});
      }
      Line& line = lines.back();
      line.width += size.width + (line.sizes.empty() ? 0 : options_.gap);
      line.height = std::max(line.height, size.height);
      line.sizes.push_back(size);
    }
    return lines;
  }

  const WrapOptions options_;
};

}  // namespace

Element Wrap(WrapOptions options, std::vector<Element> children) {
  return Element(std::make_unique<WrapWidget>(options, std::move(children)));
}

}  // namespace mimikit
