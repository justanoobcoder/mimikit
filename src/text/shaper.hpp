#ifndef MIMIKIT_TEXT_SHAPER_HPP_
#define MIMIKIT_TEXT_SHAPER_HPP_

#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "core/font_face.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/text_style.hpp"
#include "text/font_provider.hpp"
#include "text/unicode.hpp"

struct hb_font_t;

namespace mimikit {

// The vertical metrics of a font at one size. All are distances, so none is negative in a sane
// font.
struct FontMetrics {
  float ascent = 0;   // Above the baseline.
  float descent = 0;  // Below the baseline.
  float line_gap = 0;
};

// What decides about the glyphs of a text and their size.
struct TextStyle {
  FontQuery font{};
  float size = 14;  // Pixels per em.

  bool operator==(const TextStyle&) const = default;
};

// The style of a text from the byte `begin` on, up to where the next one begins.
struct TextStyleRun {
  size_t begin = 0;
  TextStyle style{};

  bool operator==(const TextStyleRun&) const = default;
};

struct ShapedGlyph {
  uint32_t id = 0;  // The index in the font.
  // The byte offset in the text where the glyph's HarfBuzz cluster starts. Such a cluster need not
  // be a grapheme cluster.
  size_t cluster = 0;
  float advance = 0;
  Point offset{};  // From the pen position, with y growing downwards.

  bool operator==(const ShapedGlyph&) const = default;
};

// Glyphs of one font and direction, in visual order from left to right.
struct ShapedRun {
  std::shared_ptr<const FontFace> font{};
  float size = 0;  // Pixels per em.
  bool right_to_left = false;
  FontMetrics metrics{};
  std::vector<ShapedGlyph> glyphs{};
  float advance = 0;  // The sum of the glyphs' advances.
  size_t begin = 0;   // The bytes of the text that the glyphs show.
  size_t end = 0;
};

// Consecutive code points that are shaped together: one font, size, script and bidi level.
struct TextItem {
  size_t begin = 0;  // Indices of code points.
  size_t end = 0;
  std::shared_ptr<const FontFace> font{};
  float size = 0;       // Pixels per em.
  uint32_t script = 0;  // An hb_script_t.
};

// One bidi paragraph, analysed and ready to be cut into lines.
struct ItemizedText {
  DecodedText text{};
  std::vector<TextItem> items{};     // In logical order, covering the text.
  std::vector<uint8_t> levels{};     // The bidi level of each code point.
  std::vector<bool> grapheme_end{};  // Whether a grapheme cluster ends after each code point.
  uint8_t base_level = 0;            // Odd for a right-to-left paragraph.
  // What the style at the start of the paragraph matched, and its size: an empty one is as high.
  std::shared_ptr<const FontFace> primary{};
  float size = 0;
};

// The glyphs of each item on its own, in the order of ItemizedText::items.
using ShapedItems = std::vector<std::vector<ShapedGlyph>>;

// Turns text into glyphs. UI thread only.
//
// No hinting: all lengths are logical pixels and do not depend on the display scale.
class Shaper {
 public:
  // `provider` must outlive the shaper.
  explicit Shaper(FontProvider& provider);
  Shaper(const Shaper&) = delete;
  Shaper& operator=(const Shaper&) = delete;
  ~Shaper();

  // Splits a paragraph, which has no newlines, into items and picks a font for each grapheme
  // cluster. Fails if a style matches no font. `styles` is not empty, ascends and starts at or
  // before the paragraph; its offsets are those of `text`. A cluster has the style of its start, so
  // a style that begins inside of one never takes a mark off its letter.
  std::expected<ItemizedText, Error> Itemize(DecodedText text, std::span<const TextStyleRun> styles,
                                             TextDirection direction = TextDirection::kAuto);

  // Shapes every item of `text` whole, to measure it.
  ShapedItems ShapeItems(const ItemizedText& text);

  // Shapes the code points from `begin` to `end` as one line: its runs from left to right. An item
  // that the line does not cut is taken from `whole`, which ShapeItems made, instead of being
  // shaped again.
  std::vector<ShapedRun> ShapeLine(const ItemizedText& text, size_t begin, size_t end,
                                   const ShapedItems* whole = nullptr);

  // Returns the metrics of `face` at `size`.
  FontMetrics Metrics(const std::shared_ptr<const FontFace>& face, float size);

 private:
  struct FontDeleter {
    void operator()(hb_font_t* font) const;
  };
  struct Font {
    std::shared_ptr<const FontFace> face{};  // Keeps the data that HarfBuzz reads.
    std::unique_ptr<hb_font_t, FontDeleter> font{};
    float units_per_em = 0;
  };

  const Font& GetFont(const std::shared_ptr<const FontFace>& face);
  bool Covers(const std::shared_ptr<const FontFace>& face, std::u32string_view code_points);
  // `primary` is what `query` matched, and `previous` the font of the cluster before, if any.
  std::shared_ptr<const FontFace> PickFont(const std::shared_ptr<const FontFace>& primary,
                                           const FontQuery& query, std::u32string_view cluster,
                                           const std::shared_ptr<const FontFace>& previous);
  // Shapes part of an item. The glyphs name bytes of the text.
  std::vector<ShapedGlyph> ShapePart(const ItemizedText& text, const TextItem& item, size_t begin,
                                     size_t end, bool right_to_left);

  FontProvider& provider_;
  std::map<uint64_t, Font> fonts_;  // By face id.
};

}  // namespace mimikit

#endif  // MIMIKIT_TEXT_SHAPER_HPP_
