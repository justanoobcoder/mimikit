#ifndef MIMIKIT_TEXT_TEXT_LAYOUT_HPP_
#define MIMIKIT_TEXT_TEXT_LAYOUT_HPP_

#include <cstddef>
#include <expected>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "scene/color.hpp"
#include "scene/glyph_run.hpp"
#include "text/font_provider.hpp"
#include "text/shaper.hpp"

namespace mimikit {

struct TextStyle {
  FontQuery font{};
  float size = 14;  // Pixels per em.
  Color color{};
};

// One line of a layout. Positions are relative to the layout's top left corner.
struct TextLine {
  size_t begin = 0;  // The bytes of the text on this line, without the newline that ends it.
  size_t end = 0;
  float x = 0;  // The left edge of the text, not counting spaces that hang past either edge.
  float baseline = 0;
  float ascent = 0;
  float descent = 0;
  float width = 0;                // Without the spaces that end the line.
  float runs_x = 0;               // Where the first run starts: left of `x` if spaces hang there.
  std::vector<ShapedRun> runs{};  // From left to right, each starting where the last one ends.
};

// Text broken into lines and shaped. UI thread only.
class TextLayout {
 public:
  // Lays out `text`, in which every newline starts a new paragraph, and wraps lines longer than
  // `max_width` if one is given. Fails if the style matches no font.
  static std::expected<TextLayout, Error> Create(Shaper& shaper, std::string_view text,
                                                 const TextStyle& style,
                                                 std::optional<float> max_width = std::nullopt);

  // The width of the widest line and the height of all lines. Right-to-left lines are aligned to
  // `max_width`, so they may lie to the right of this.
  Size size() const { return size_; }
  // At least one, also for empty text.
  std::span<const TextLine> lines() const { return lines_; }

  // Returns the glyphs to draw, with the layout's top left corner at `origin`.
  std::vector<GlyphRun> GlyphRuns(Point origin) const;

 private:
  TextLayout() = default;

  std::vector<TextLine> lines_;
  Size size_{};
  Color color_{};
};

}  // namespace mimikit

#endif  // MIMIKIT_TEXT_TEXT_LAYOUT_HPP_
