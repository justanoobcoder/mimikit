#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mimikit/element.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/follow.hpp"
#include "ui/one_child.hpp"
#include "ui/painter.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

class DropAreaWidget final : public OneChild<Widget> {
 public:
  DropAreaWidget(DropAreaOptions options, Element child)
      : OneChild(std::move(child), Role::kGroup),
        on_drop_(std::move(options.on_drop)),
        radius_(options.radius) {
    // The Root finds the area for the files again in the Paint that this asks for.
    FollowShown(*this, disabled_effect_, std::move(options.disabled), disabled_);
  }

  bool only_places() const override { return true; }
  bool takes_files() const override { return on_drop_ && !disabled_; }

  void OnFilesOver(bool over) override {
    over_ = over;
    RequestPaint();
  }

  void OnFilesDropped(const std::vector<std::string>& paths) override { on_drop_(paths); }

  void Paint(Painter& painter) override {
    Widget::Paint(painter);
    if (over_) {
      painter.DrawRect({.rect = bounds(),
                        .radius = radius_,
                        .border_width = style::kRingWidth,
                        .border_color = painter.theme().ring});
    }
  }

 private:
  const std::function<void(const std::vector<std::string>&)> on_drop_;
  const float radius_;
  bool disabled_ = false;
  bool over_ = false;
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> disabled_effect_;
};

}  // namespace

Element DropArea(DropAreaOptions options, Element child) {
  return Element(std::make_unique<DropAreaWidget>(std::move(options), std::move(child)));
}

}  // namespace mimikit
