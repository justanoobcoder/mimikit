#include "ui/root.hpp"

#include <utility>

#include "ui/painter.hpp"
#include "ui/style.hpp"

namespace mimikit {

Root::Root(Shaper& shaper, Element content, std::function<void()> on_invalidate,
           std::function<void(const Error&)> on_error)
    : shaper_(shaper),
      on_invalidate_(std::move(on_invalidate)),
      on_error_(std::move(on_error)),
      content_(std::move(content).Take()) {
  content_->set_root(this);
}

void Root::Paint(Size size, Frame& frame) {
  invalid_ = false;
  LayoutContext context{.shaper = shaper_};
  content_->Arrange({.width = size.width, .height = size.height}, context);
  if (context.error && !error_reported_) {
    error_reported_ = true;
    on_error_(*context.error);
  }
  frame.background = style::kBackground;
  Painter painter(frame);
  content_->Paint(painter);
}

void Root::Invalidate() {
  if (!invalid_) {
    invalid_ = true;
    on_invalidate_();
  }
}

}  // namespace mimikit
