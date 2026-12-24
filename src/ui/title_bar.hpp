#ifndef MIMIKIT_UI_TITLE_BAR_HPP_
#define MIMIKIT_UI_TITLE_BAR_HPP_

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "core/input.hpp"
#include "core/window_frame.hpp"
#include "mimikit/app.hpp"
#include "mimikit/geometry.hpp"
#include "text/text_layout.hpp"
#include "ui/accessible_tree.hpp"
#include "ui/painter.hpp"
#include "ui/widget.hpp"

namespace mimikit {

class TitleBarButton;

// The title bar that a Root draws where the window system draws none: the title and the buttons to
// minimize, maximize and close the window. A drag on it moves the window, a double click maximizes
// it and the secondary button opens the window menu. It never takes the focus. UI thread only.
class TitleBar final : public Widget {
 public:
  TitleBar();

  // Shows what these say from now on, and asks for a new frame if that looks different.
  void Show(const WindowFrameState& frame, std::string_view title, const TitleBarLabels& labels);
  // Draws the bar and, along the edges of a window of size `window` that can be resized, its
  // border.
  void Paint(Painter& painter) override;
  void PaintBorder(Painter& painter, Size window) const;
  // Adds the nodes of the buttons, as children of the window. The title is the name of that.
  void AddAccessibleNodes(AccessibleTreeBuilder& builder) const;
  // Returns the button with this id that is shown, or null.
  Widget* FindButton(uint64_t id) const;

  bool PressMovesFocus(Point /*point*/) const override { return false; }
  void OnPointer(const PointerEvent& event) override;

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override;
  // Puts the buttons at the right and the title in the middle of the window, or beside them.
  void OnArrange(LayoutContext& context) override;

 private:
  WindowFrameState frame_{};
  std::string title_;
  std::optional<PreparedText> prepared_;  // Of `title_`, made when it is arranged.
  std::optional<TextLayout> layout_;      // None if there is no room for the title.
  Point title_at_{};
  std::optional<Point> press_;  // Where the primary button went down, until it moves or goes up.
  // From left to right. Owned as children, and left without a place while not shown.
  std::array<TitleBarButton*, 3> buttons_{};
};

// Returns the edge or corner that a press at `point` of a window of size `window` resizes, if any.
std::optional<WindowEdge> ResizeEdgeAt(const WindowFrameState& frame, Size window, Point point);

// Returns the shape of the pointer over `edge`.
CursorShape ResizeCursor(WindowEdge edge);

}  // namespace mimikit

#endif  // MIMIKIT_UI_TITLE_BAR_HPP_
