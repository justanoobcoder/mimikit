#ifndef MIMIKIT_UI_ACCESSIBLE_NAME_HPP_
#define MIMIKIT_UI_ACCESSIBLE_NAME_HPP_

#include <optional>
#include <string>
#include <utility>

#include "mimikit/prop.hpp"
#include "mimikit/signal.hpp"
#include "ui/follow.hpp"
#include "ui/widget.hpp"

namespace mimikit {

// The `accessible_name` that the app gives a widget. A member of that widget. UI thread only.
class AccessibleName {
 public:
  // Follows `name`, and asks for a frame of `widget`, the owner of this, when it changes. Call it
  // once.
  void Start(Widget& widget, Prop<std::string> name) {
    Follow(effect_, std::move(name), [this, &widget](std::string value) {
      if (value != text_) {
        text_ = std::move(value);
        widget.RequestPaint();  // After which assistive technology is told.
      }
    });
  }

  const std::string& text() const { return text_; }

 private:
  std::string text_;
  std::optional<Effect> effect_;  // Last, so that it stops before what it writes to is destroyed.
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_ACCESSIBLE_NAME_HPP_
