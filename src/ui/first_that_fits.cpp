// FirstThatFits, which shows the first of its children that has room.

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

#include "mimikit/widgets.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// Only the child that is shown is in the tree. The others are kept beside it.
class FirstThatFitsWidget final : public Widget {
 public:
  explicit FirstThatFitsWidget(std::vector<Element> children) : Widget(Role::kGroup) {
    for (Element& child : children) {
      kept_.push_back(std::move(child).Take());
      choices_.push_back(kept_.back().get());
      Hold(*choices_.back());
    }
  }

  bool only_places() const override { return true; }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    if (choices_.empty()) {
      return {};
    }
    return Choose(constraints.max.width, context).Measure(constraints, context);
  }

  float OnMinWidth(LayoutContext& context) override {
    return choices_.empty() ? 0 : choices_.back()->MinWidth(context);
  }

  void OnArrange(LayoutContext& context) override {
    if (choices_.empty()) {
      return;
    }
    Widget& choice = Choose(bounds().width, context);
    Show(choice);
    choice.Measure({.max = {.width = bounds().width, .height = bounds().height}}, context);
    choice.Arrange(bounds(), context);
  }

 private:
  // Returns the first child that needs no more than `room`, or else the last one.
  Widget& Choose(float room, LayoutContext& context) const {
    for (size_t i = 0; i + 1 < choices_.size(); ++i) {
      if (choices_[i]->Measure({}, context).width <= room + style::kFitTolerance) {
        return *choices_[i];
      }
    }
    return *choices_.back();
  }

  // Puts `choice` into the tree, in place of the one that is there.
  void Show(const Widget& choice) {
    if (!children().empty() && children()[0].get() == &choice) {
      return;
    }
    std::vector<std::unique_ptr<Widget>> added;
    for (std::unique_ptr<Widget>& child : kept_) {
      if (child.get() == &choice) {
        added.push_back(std::move(child));
      }
    }
    std::erase(kept_, nullptr);
    const size_t place = children().size();
    for (std::unique_ptr<Widget>& gone : SetChildrenInArrange(std::move(added), {{place}})) {
      Hold(*gone);
      kept_.push_back(std::move(gone));
    }
  }

  std::vector<Widget*> choices_;               // All of them, in the order of the app.
  std::vector<std::unique_ptr<Widget>> kept_;  // Those that are not shown.
};

}  // namespace

Element FirstThatFits(std::vector<Element> children) {
  return Element(std::make_unique<FirstThatFitsWidget>(std::move(children)));
}

}  // namespace mimikit
