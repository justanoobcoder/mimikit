#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/button.hpp"
#include "ui/context_menu.hpp"
#include "ui/follow.hpp"
#include "ui/one_child.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// The button of a MenuButton, which owns the menu: a Button, by default with an arrow
// after its label.
class MenuButtonWidget : public OneChild<MenuOwner> {
 public:
  explicit MenuButtonWidget(MenuButtonOptions options)
      : OneChild(Element(std::make_unique<Face>(*this, options)), Role::kGroup),
        items_(std::move(options.items)) {
    // The Face drops only its own input, and the menu is this widget's.
    Follow(disabled_effect_, std::move(options.disabled), [this](bool disabled) {
      if (disabled) {
        DropInput();
      }
    });
  }

  bool OnKey(const KeyEvent& event) override {
    if (event.key != Key::kDown || !event.pressed || HasCommandModifier(event.modifiers)) {
      return false;
    }
    if (!event.repeated) {
      Open();
    }
    return true;
  }

 private:
  class Face : public ButtonWidget {
   public:
    Face(MenuButtonWidget& owner, const MenuButtonOptions& options)
        : ButtonWidget({.label = options.label,
                        .icon = options.icon,
                        .disabled = options.disabled,
                        .kind = options.kind,
                        .accessible_name = options.accessible_name}),
          owner_(owner),
          arrow_(options.arrow) {}

    void Describe(AccessibleNode& node) const override {
      ButtonWidget::Describe(node);
      node.states.expandable = true;
      node.states.expanded = owner_.menu_open();
    }

   protected:
    void OnClick() override { owner_.Open(); }
    bool held() const override { return owner_.menu_open(); }
    float trailing_width() const override {
      return arrow_ ? style::kArrowGap + (2 * style::kArrowSize) : 0;
    }
    void PaintTrailing(Painter& painter) override {
      if (!arrow_) {
        return;
      }
      const Rect& label = children()[0]->bounds();
      painter.DrawDownArrow({.x = label.x + label.width + style::kArrowGap + style::kArrowSize,
                             .y = bounds().y + ((bounds().height + style::kArrowSize) / 2)},
                            painter.text_color());
    }

   private:
    MenuButtonWidget& owner_;  // The parent.
    const bool arrow_;
  };

  // Opens the menu below the button, unless it has no items.
  void Open() {
    if (!items_) {
      return;
    }
    std::vector<MenuItem> items = Untracked(items_);
    if (!items.empty()) {
      OpenMenu(std::move(items), PlaceInWindow(bounds()));
    }
  }

  const std::function<std::vector<MenuItem>()> items_;
  std::optional<Effect> disabled_effect_;  // Last, so that it stops first.
};

}  // namespace

Element MenuButton(MenuButtonOptions options) {
  return Element(std::make_unique<MenuButtonWidget>(std::move(options)));
}

}  // namespace mimikit
