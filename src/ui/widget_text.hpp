#ifndef MIMIKIT_UI_WIDGET_TEXT_HPP_
#define MIMIKIT_UI_WIDGET_TEXT_HPP_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "core/text_input.hpp"
#include "mimikit/geometry.hpp"

namespace mimikit {

// The text of a widget as assistive technology reads it, see Widget::accessible_text. It has no
// preedit, also where one is shown in it. Offsets are bytes on code point boundaries of text(), and
// points and rectangles are in the coordinates of the widget's bounds(). UI thread only.
class WidgetText {
 public:
  WidgetText() = default;
  WidgetText(const WidgetText&) = delete;
  WidgetText& operator=(const WidgetText&) = delete;
  virtual ~WidgetText() = default;

  virtual const std::string& text() const = 0;
  virtual TextSelection selection() const = 0;
  // Never the same for two states of the text and the selection. What changes either must ask for a
  // paint, also if nothing looks different.
  virtual uint64_t text_revision() const = 0;

  // These three are of the text as it was last laid out, and find nothing before that. Letters that
  // are scrolled out of view have a place too.

  // Returns what covers the letters of `range`, which is not empty.
  virtual Rect GetTextBounds(TextRange range) const = 0;
  // Returns the line that holds `offset`, up to the start of the next one.
  virtual TextRange GetLine(size_t offset) const = 0;
  // Returns the offset of the letter that is seen at `point`.
  virtual std::optional<size_t> FindLetter(Point point) const = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_WIDGET_TEXT_HPP_
