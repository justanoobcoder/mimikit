#ifndef MIMIKIT_UI_PAINTER_HPP_
#define MIMIKIT_UI_PAINTER_HPP_

#include "mimikit/color.hpp"
#include "mimikit/geometry.hpp"
#include "scene/frame.hpp"
#include "text/text_layout.hpp"

namespace mimikit {

// What widgets draw with: appends to a frame, back to front.
class Painter {
 public:
  // `frame` must have its scale and outlive the painter.
  explicit Painter(Frame& frame) : frame_(frame) {}

  // Draws a rectangle with its edges moved to the nearest physical pixels, so that they are sharp
  // at any scale. Rectangles that share an edge still do.
  void DrawRect(RoundedRect rect);
  // Draws `layout` with its top left corner at `origin`, which is not moved: the renderer puts the
  // glyphs on pixels itself.
  void DrawText(const TextLayout& layout, Point origin, Color color);

 private:
  Frame& frame_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_PAINTER_HPP_
