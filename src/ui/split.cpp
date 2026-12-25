// Split, whose panel the user makes larger or smaller beside the content.

#include <algorithm>
#include <memory>
#include <utility>

#include "mimikit/geometry.hpp"
#include "mimikit/widgets.hpp"
#include "ui/divider.hpp"
#include "ui/painter.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// Returns what to place for `side`: what an If or a Show around it shows, or null if that is
// hidden.
Widget* Shown(Widget* side) {
  while (side->transparent() && side->children().size() <= 1) {
    if (side->children().empty()) {
      return nullptr;
    }
    side = side->children()[0].get();
  }
  return side;
}

class SplitWidget final : public Widget {
 public:
  SplitWidget(PanelSide side, PanelResize resize, Element panel, Element content)
      : Widget(Role::kGroup),
        horizontal_(side == PanelSide::kLeft || side == PanelSide::kRight),
        at_end_(side == PanelSide::kRight || side == PanelSide::kBottom) {
    std::unique_ptr<Widget> first = std::move(panel).Take();
    std::unique_ptr<Widget> second = std::move(content).Take();
    auto divider = std::make_unique<Divider>(side, std::move(resize));
    panel_ = first.get();
    content_ = second.get();
    divider_ = divider.get();
    if (at_end_) {
      std::swap(first, second);
    }
    // Tab goes through them as they lie in the window.
    Append(std::move(first));
    Append(std::move(divider));
    Append(std::move(second));
  }

  bool only_places() const override { return true; }

  Widget* HitTest(Point point) override {
    // It lies over both.
    if (Contains(divider_->bounds(), point)) {
      return divider_;
    }
    return Widget::HitTest(point);
  }

  void Paint(Painter& painter) override {
    PaintChild(painter, *panel_);
    PaintChild(painter, *content_);
    if (!split_) {
      return;
    }
    const Color color = painter.theme().border;
    if (horizontal_) {
      painter.DrawVerticalSeparator({.x = line_, .y = bounds().y}, bounds().height, color);
    } else {
      painter.DrawSeparator({.x = bounds().x, .y = line_}, bounds().width, color);
    }
    PaintChild(painter, *divider_);
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    Widget* const shown_panel = Shown(panel_);
    Widget* const shown_content = Shown(content_);
    if (shown_panel == nullptr || shown_content == nullptr) {
      Widget* const only = shown_panel != nullptr ? shown_panel : shown_content;
      return only != nullptr ? only->Measure({.max = constraints.max}, context) : Size{};
    }
    const float length = divider_->Fit(Along(constraints.max));
    const Size panel = shown_panel->Measure(Exactly(length, constraints.max), context);
    Size rest = constraints.max;
    float& along = horizontal_ ? rest.width : rest.height;
    along = std::max(along - length - style::kSeparatorWidth, 0.0F);
    const Size content = shown_content->Measure({.max = rest}, context);
    const float total = length + style::kSeparatorWidth + Along(content);
    return horizontal_ ? Size{.width = total, .height = std::max(panel.height, content.height)}
                       : Size{.width = std::max(panel.width, content.width), .height = total};
  }

  float OnMinWidth(LayoutContext& context) override {
    Widget* const panel = Shown(panel_);
    Widget* const content = Shown(content_);
    if (horizontal_ && panel != nullptr && content != nullptr) {
      return divider_->least();
    }
    return std::max(panel != nullptr ? panel->MinWidth(context) : 0,
                    content != nullptr ? content->MinWidth(context) : 0);
  }

  void OnArrange(LayoutContext& context) override {
    split_ = Shown(panel_) != nullptr && Shown(content_) != nullptr;
    if (!split_) {
      ArrangeIn(*panel_, bounds(), context);
      ArrangeIn(*content_, bounds(), context);
      divider_->Hide(context);
      return;
    }
    const Size room{.width = bounds().width, .height = bounds().height};
    const float length = divider_->Fit(Along(room));
    Rect panel = bounds();
    Rect content = bounds();
    (horizontal_ ? panel.width : panel.height) = length;
    (horizontal_ ? content.width : content.height) =
      std::max(Along(room) - length - style::kSeparatorWidth, 0.0F);
    if (at_end_) {
      (horizontal_ ? panel.x : panel.y) += Along(room) - length;
    } else {
      (horizontal_ ? content.x : content.y) += length + style::kSeparatorWidth;
    }
    line_ = horizontal_ ? bounds().x : bounds().y;
    line_ += at_end_ ? Along(room) - length - style::kSeparatorWidth : length;
    ArrangeIn(*panel_, panel, context);
    ArrangeIn(*content_, content, context);
    divider_->Place(bounds(), length, context);
  }

 private:
  float Along(Size size) const { return horizontal_ ? size.width : size.height; }

  // Returns the constraints of a panel of `length`.
  Constraints Exactly(float length, Size max) const {
    (horizontal_ ? max.width : max.height) = length;
    return {.min = horizontal_ ? Size{.width = length} : Size{.height = length}, .max = max};
  }

  static void ArrangeIn(Widget& side, const Rect& place, LayoutContext& context) {
    if (Widget* const shown = Shown(&side)) {
      shown->Measure({.max = {.width = place.width, .height = place.height}}, context);
      shown->Arrange(place, context);
    }
    side.Enclose();
  }

  const bool horizontal_;    // The panel is at the left or the right.
  const bool at_end_;        // At the right or the bottom.
  Widget* panel_ = nullptr;  // The three children.
  Widget* content_ = nullptr;
  Divider* divider_ = nullptr;
  bool split_ = false;  // Whether both are there.
  float line_ = 0;      // Where the line between them starts.
};

}  // namespace

Element Split(SplitOptions options, Element panel, Element content) {
  PanelResize resize{.size = std::move(options.size),
                     .min = options.min,
                     .max = options.max,
                     .min_content = options.min_content,
                     .initial = options.initial,
                     .accessible_name = std::move(options.accessible_name)};
  return Element(std::make_unique<SplitWidget>(options.side, std::move(resize), std::move(panel),
                                               std::move(content)));
}

}  // namespace mimikit
