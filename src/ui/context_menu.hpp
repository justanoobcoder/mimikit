#ifndef MIMIKIT_UI_CONTEXT_MENU_HPP_
#define MIMIKIT_UI_CONTEXT_MENU_HPP_

#include <optional>
#include <vector>

#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "text/text_editor.hpp"
#include "ui/widget.hpp"

namespace mimikit {

// A widget that opens a menu in a popup.
class MenuOwner : public Widget {
 public:
  void OnPopupClosed() override;

 protected:
  explicit MenuOwner(Role role) : Widget(role) {}

  // Shows a menu of `items`, which are not empty, next to `anchor`, a rect of the window that then
  // moves with this widget. Only in response to input. Once the menu has closed, the on_click of
  // the chosen item runs from an effect of this widget, so not if the widget is gone by then.
  void OpenMenu(std::vector<MenuItem> items, const Rect& anchor);
  bool menu_open() const { return menu_open_; }
  // Puts what is selected in `editor` on the clipboard of `kind`. Returns false, and does nothing,
  // if nothing is selected.
  bool CopySelection(const TextEditor& editor, ClipboardKind kind);

 private:
  void MenuClosed();

  bool menu_open_ = false;
  std::optional<Effect> menu_effect_;  // Follows the open menu.
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_CONTEXT_MENU_HPP_
