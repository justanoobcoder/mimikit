#ifndef MIMIKIT_UI_ONE_CHILD_HPP_
#define MIMIKIT_UI_ONE_CHILD_HPP_

#include <concepts>
#include <memory>
#include <utility>

#include "mimikit/element.hpp"
#include "mimikit/geometry.hpp"
#include "ui/widget.hpp"

namespace mimikit {

// A `Base` around one child, which layout cannot tell from the child itself.
template <std::derived_from<Widget> Base>
class OneChild : public Base {
 public:
  float line_height() const override { return this->children()[0]->line_height(); }
  Constraints limits() const override { return this->children()[0]->limits(); }

 protected:
  // `args` are those of the constructor of Base.
  template <typename... Args>
  explicit OneChild(Element child, Args&&... args) : Base(std::forward<Args>(args)...) {
    std::unique_ptr<Widget> shown = std::move(child).Take();
    this->set_grow(shown->grow());
    if (shown->part()) {
      this->set_part(*shown->part());
    }
    this->Append(std::move(shown));
  }

  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    return this->children()[0]->Measure(constraints, context);
  }
  float OnMinWidth(LayoutContext& context) override {
    return this->children()[0]->MinWidth(context);
  }
  void OnArrange(LayoutContext& context) override {
    this->children()[0]->Arrange(this->bounds(), context);
  }
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_ONE_CHILD_HPP_
