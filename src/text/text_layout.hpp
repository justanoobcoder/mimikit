#ifndef MIMIKIT_TEXT_TEXT_LAYOUT_HPP_
#define MIMIKIT_TEXT_TEXT_LAYOUT_HPP_

#include <cstddef>
#include <expected>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "core/font_face.hpp"
#include "mimikit/color.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/text_style.hpp"
#include "scene/glyph_run.hpp"
#include "text/shaper.hpp"

namespace mimikit {

// How a text is broken into lines and where these go.
struct LineOptions {
  // Above 0, text that needs more lines ends the last one with U+2026, cut between grapheme
  // clusters so that the line fits the width, unless the ellipsis alone is wider. The caret
  // functions of such a layout stop where the text is cut.
  int max_lines = 0;
  // The part of the free width of a line that goes before its start: 0.5 centers it.
  float before = 0;
  // With another than kAnywhere, a line may be wider than the text, unless there are `max_lines`:
  // then each such line ends with U+2026.
  TextWrap wrap = TextWrap::kAnywhere;
  // How far the first line of the text starts from the edge where it would. May be below 0.
  float indent = 0;
  // Without it, that of the fonts on the line, with their gap between two lines.
  std::optional<LineHeight> height{};
};

// One line of a layout. Positions are relative to the layout's top left corner.
struct TextLine {
  size_t begin = 0;  // The bytes of the text on this line, without the newline that ends it.
  size_t end = 0;
  float x = 0;  // The left edge of the text, not counting spaces that hang past either edge.
  float baseline = 0;
  // From the baseline to the top and to the bottom of the line. Not always those of the fonts on
  // it, see LineOptions::height, and one of them may be below 0 for a low line.
  float ascent = 0;
  float descent = 0;
  float width = 0;             // Without the spaces that end the line.
  float advance = 0;           // With them: where a caret after the last one goes.
  float runs_x = 0;            // Where the first run starts: left of `x` if spaces hang there.
  bool right_to_left = false;  // The direction of its paragraph.
  bool cut = false;            // An ellipsis stands for the text after `end`, up to the next line.
  std::vector<ShapedRun> runs{};  // From left to right, each starting where the last one ends.
  // Whether a grapheme cluster starts or ends before byte `begin + i`, up to `end`.
  std::vector<bool> boundaries{};
};

// The color of a text from the byte `begin` on, up to where the next one begins.
struct TextColorRun {
  size_t begin = 0;
  Color color{};
};

// A horizontal stretch of a line, relative to the layout's origin.
struct TextSpan {
  float left = 0;
  float right = 0;

  bool operator==(const TextSpan&) const = default;
};

// Returns what shows that the line break after `line` is selected: a stub past its end, a third of
// its height wide, so that selected empty lines can be seen.
TextSpan BreakSpan(const TextLine& line);

// Text broken into lines and shaped. UI thread only.
class TextLayout {
 public:
  // Lays out `text` once. A caller that may need another width keeps a PreparedText instead.
  static std::expected<TextLayout, Error> Create(Shaper& shaper, std::string_view text,
                                                 const TextStyle& style,
                                                 std::optional<float> max_width = std::nullopt);

  // The width of the widest line and the height of all lines. Lines that do not start at the left
  // are aligned to the maximum width, so they may lie to the right of this.
  Size size() const { return size_; }
  // At least one, also for empty text.
  std::span<const TextLine> lines() const { return lines_; }
  // Where the first line of a layout put below this one starts: after the last line and its gap.
  float next_top() const { return next_top_; }
  // How far from its baseline a line may have ink.
  float overhang() const { return overhang_; }

  // Returns the glyphs to draw in `color`, with the layout's top left corner at `origin`. Lines
  // that cannot have ink between `top` and `bottom`, in the coordinates of `origin`, are left out.
  std::vector<GlyphRun> GlyphRuns(Point origin, Color color,
                                  float top = -std::numeric_limits<float>::infinity(),
                                  float bottom = std::numeric_limits<float>::infinity()) const;
  // The same in several colors, which are not empty, ascend and start at byte 0. What is drawn as
  // one glyph, such as a ligature, has the color of its start.
  std::vector<GlyphRun> GlyphRuns(Point origin, std::span<const TextColorRun> colors,
                                  float top = -std::numeric_limits<float>::infinity(),
                                  float bottom = std::numeric_limits<float>::infinity()) const;

  // Offsets below are bytes of the text, and positions are relative to the layout's origin. A caret
  // stands only between grapheme clusters, so an offset inside one counts as its start. A ligature
  // is split evenly among its clusters.

  // Returns the x of a caret before the byte `offset`, on the first line that ends at or after it:
  // the edge where the letter after the offset starts, or at the end of the line, where the last
  // letter ends.
  float CaretX(size_t offset) const;
  // The same on `line`, which must be one of lines(). An offset outside of it counts as the nearer
  // end of the line, so this tells apart the two places of an offset where a line wraps.
  float CaretX(size_t offset, size_t line) const;

  // Returns the caret offset nearest to `x` on `line`, which must be one of lines(): the middle of
  // a letter decides between its two sides. Left or right of the line gives the offset at that end.
  size_t OffsetAt(float x, size_t line = 0) const;

  // Returns where the grapheme cluster starts that `x` is on, on `line`, which must be one of
  // lines(): either half of a letter gives that letter. Left or right of the line gives the letter
  // at that end, and an empty line its start.
  size_t ClusterAt(float x, size_t line = 0) const;

  // Returns what covers the bytes from `begin` to `end` on `line`, which must be one of lines(),
  // from left to right, with neighbours merged. Mixed directions may give several spans.
  std::vector<TextSpan> SelectionSpans(size_t begin, size_t end, size_t line = 0) const;

 private:
  friend class PreparedText;
  TextLayout() = default;

  std::vector<TextLine> lines_;
  Size size_{};
  float next_top_ = 0;
  float overhang_ = 0;
};

// Text analysed and measured, which only depends on the text and its styles, so that wrapping it to
// another width is cheap. A widget keeps one for as long as those stay. UI thread only.
class PreparedText {
 public:
  // Prepares `text`, in which every newline starts a new paragraph. `shaper` must outlive the
  // result. Fails if the style matches no font.
  static std::expected<PreparedText, Error> Create(Shaper& shaper, std::string_view text,
                                                   const TextStyle& style);
  // The same for a text of several styles, which are as Shaper::Itemize takes them, from byte 0,
  // and with the direction of all its paragraphs.
  static std::expected<PreparedText, Error> Create(Shaper& shaper, std::string_view text,
                                                   std::vector<TextStyleRun> styles,
                                                   TextDirection direction = TextDirection::kAuto);

  // The width that fits every paragraph on one line.
  float natural_width() const { return natural_width_; }

  // Breaks the lines that are longer than `max_width`, if one is given.
  TextLayout Wrap(std::optional<float> max_width = std::nullopt,
                  const LineOptions& options = {}) const;

  // Returns the narrowest width for a text with these options: that of its longest word or line, or
  // of an ellipsis if that is enough.
  float MinWidth(const LineOptions& options) const;

  // Returns the width of the U+2026 that ends a cut line, in the style where it is the widest.
  float EllipsisWidth() const;

 private:
  // What one paragraph keeps. `text` has the byte offsets, grapheme boundaries and bidi levels.
  struct Paragraph {
    ItemizedText text{};
    ShapedItems items{};
    // By code point, with one more for the end: the advance of the text before it, and where the
    // spaces that precede it start. Positions are doubles, as floats would be off by pixels far
    // into a long paragraph.
    std::vector<double> positions{};
    std::vector<size_t> trimmed{};
    std::vector<char> breaks{};  // Whether UAX 14 allows a break after each code point.
  };

  PreparedText(Shaper& shaper, std::vector<TextStyleRun> styles)
      : shaper_(&shaper), styles_(std::move(styles)), ellipses_(styles_.size()) {}

  void Measure(Paragraph& paragraph);
  std::vector<size_t> LineEnds(const Paragraph& paragraph, size_t begin, double max_width,
                               TextWrap wrap) const;
  TextLine MakeLine(const Paragraph& paragraph, size_t begin, size_t end) const;
  std::vector<TextLine> Break(const Paragraph& paragraph, std::optional<float> max_width,
                              float indent, size_t max_lines, TextWrap wrap) const;
  TextLine CutLine(const Paragraph& paragraph, size_t offset, std::optional<float> max_width) const;
  // Returns the U+2026 in the style with this index.
  const ShapedRun& Ellipsis(size_t style) const;
  // Returns the index of the style of the byte `offset`.
  size_t StyleAt(size_t offset) const;
  float LineGap(const TextLine& line, const ItemizedText& paragraph) const;
  // Makes `line` as high as `height` says, with its letters in the middle.
  static void SetHeight(TextLine& line, const LineHeight& height, const ItemizedText& paragraph);

  Shaper* shaper_;
  std::vector<TextStyleRun> styles_;  // Never empty.
  std::vector<Paragraph> paragraphs_;
  // For each style, shaped when it is first needed.
  mutable std::vector<std::optional<ShapedRun>> ellipses_;
  float natural_width_ = 0;
  float min_width_ = 0;
  // Of the first paragraph: its width on one line, and that of its first word.
  float first_width_ = 0;
  float first_word_ = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_TEXT_TEXT_LAYOUT_HPP_
