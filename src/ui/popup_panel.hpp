#ifndef MIMIKIT_UI_POPUP_PANEL_HPP_
#define MIMIKIT_UI_POPUP_PANEL_HPP_

#include <cstddef>
#include <functional>

#include "core/input.hpp"
#include "mimikit/element.hpp"
#include "mimikit/signal.hpp"
#include "ui/widget.hpp"

namespace mimikit {

// The inside of a popup: a panel around its content, which Escape closes.
class PopupPanel : public Widget {
 public:
  // Escape sets `open` to false; closing the popup is up to whoever follows it.
  PopupPanel(Element content, const Signal<bool>& open);

  bool OnKey(const KeyEvent& event) override;
  void Paint(Painter& painter) override;

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override;
  void OnArrange(LayoutContext& context) override;

 private:
  const Signal<bool> open_;
};

// Returns the height of a popup with `count` rows, which `build` makes, that are `width` wide
// inside of the panel. At most style::kPopupMaxHeight.
float PopupHeight(std::size_t count, const std::function<Element(std::size_t)>& build, float width,
                  LayoutContext& context);

}  // namespace mimikit

#endif  // MIMIKIT_UI_POPUP_PANEL_HPP_
