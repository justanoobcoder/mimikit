#ifndef MIMIKIT_TEXT_DOCUMENT_LAYOUT_HPP_
#define MIMIKIT_TEXT_DOCUMENT_LAYOUT_HPP_

#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "mimikit/color.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "scene/glyph_run.hpp"
#include "text/shaper.hpp"
#include "text/text_layout.hpp"

namespace mimikit {

// Which of its two places an offset has where a line wraps. It makes no difference elsewhere.
enum class Affinity : uint8_t {
  kDownstream,  // The start of the lower line.
  kUpstream,    // The end of the upper line.
};

// One line of a document, as it is shown.
struct DocumentLine {
  size_t begin = 0;  // The bytes of the text on this line, without the '\n' that may end it.
  size_t end = 0;
  float top = 0;
  float height = 0;  // Without the gap to the next line.
  float baseline = 0;
};

// Where the caret of an offset stands.
struct DocumentCaret {
  size_t line = 0;
  float x = 0;
};

// An offset found by a position.
struct DocumentPosition {
  size_t offset = 0;
  Affinity affinity = Affinity::kDownstream;

  bool operator==(const DocumentPosition&) const = default;
};

// The layout of a text of several paragraphs, separated by '\n', for an editor. It keeps a layout
// for each paragraph, so that a change prepares and wraps only the paragraphs that changed. Lines
// are numbered through the whole text, offsets are bytes of it, and positions are relative to the
// top left corner of the layout. UI thread only.
class DocumentLayout {
 public:
  // Lays out `text`, wrapped to `max_width` if one is given. `shaper` must outlive the result.
  // Fails if the style matches no font.
  static std::expected<DocumentLayout, Error> Create(Shaper& shaper, std::string_view text,
                                                     const TextStyle& style,
                                                     std::optional<float> max_width = std::nullopt);

  // Lays out what is now `text`, and returns how many paragraphs had to be prepared: those that
  // changed, or all for another style. Another width only wraps them again. After a failure the
  // layout is as before.
  std::expected<size_t, Error> Update(std::string_view text, const TextStyle& style,
                                      std::optional<float> max_width);

  // The width of the widest line and the height of all lines. Right-to-left lines are aligned to
  // the maximum width, so they may lie to the right of this.
  Size size() const { return size_; }
  // At least one. A '\n' at the end of the text is followed by an empty line.
  size_t line_count() const { return line_count_; }
  // Returns line number `line`, which must be below line_count().
  DocumentLine Line(size_t line) const;
  // Returns the line at the height `y`, or the nearest one if `y` is above or below all.
  size_t LineAt(float y) const;

  // Returns the line and the x of a caret before the byte `offset`. See TextLayout::CaretX.
  DocumentCaret Caret(size_t offset, Affinity affinity = Affinity::kDownstream) const;
  // Returns the caret position nearest to `x` on `line`, which must be below line_count().
  DocumentPosition PositionOnLine(float x, size_t line) const;
  // Returns the caret position nearest to `point`.
  DocumentPosition HitTest(Point point) const { return PositionOnLine(point.x, LineAt(point.y)); }

  // Returns where the grapheme cluster starts that `point` is on. See TextLayout::ClusterAt.
  size_t ClusterAt(Point point) const;

  // Returns what covers the bytes from `begin` to `end`, on the lines that show between `top` and
  // `bottom`. A selected '\n' adds a stub past the end of its line, a third of the line's height
  // wide, so that selected empty lines can be seen.
  std::vector<Rect> SelectionRects(size_t begin, size_t end,
                                   float top = -std::numeric_limits<float>::infinity(),
                                   float bottom = std::numeric_limits<float>::infinity()) const;

  // Returns the glyphs to draw in `color`, with the layout's top left corner at `origin`. Lines
  // that cannot have ink between `top` and `bottom`, in the coordinates of `origin`, are left out.
  std::vector<GlyphRun> GlyphRuns(Point origin, Color color,
                                  float top = -std::numeric_limits<float>::infinity(),
                                  float bottom = std::numeric_limits<float>::infinity()) const;

 private:
  // A paragraph and where it is in the document. Its layout is relative to itself.
  struct Paragraph {
    PreparedText prepared;
    TextLayout layout;
    size_t size = 0;  // Its bytes, without the '\n'.
    size_t begin = 0;
    size_t first_line = 0;
    double top = 0;  // A float would be off by more the further down.
  };

  explicit DocumentLayout(Shaper& shaper) : shaper_(&shaper) {}

  // Puts each paragraph after the one before it.
  void Reposition();
  const Paragraph& ParagraphOfLine(size_t line) const;
  // The last paragraph that starts at or above `y`, or the first one.
  std::vector<Paragraph>::const_iterator ParagraphAt(float y) const;

  Shaper* shaper_;
  std::string text_;
  TextStyle style_{};
  std::optional<float> max_width_;
  std::vector<Paragraph> paragraphs_;  // Never empty once created.
  size_t line_count_ = 0;
  Size size_{};
};

}  // namespace mimikit

#endif  // MIMIKIT_TEXT_DOCUMENT_LAYOUT_HPP_
