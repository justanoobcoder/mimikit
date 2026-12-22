#ifndef MIMIKIT_UI_POPUP_PANEL_HPP_
#define MIMIKIT_UI_POPUP_PANEL_HPP_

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

}  // namespace mimikit

#endif  // MIMIKIT_UI_POPUP_PANEL_HPP_
