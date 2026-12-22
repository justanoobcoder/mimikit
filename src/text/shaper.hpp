#ifndef MIMIKIT_TEXT_SHAPER_HPP_
#define MIMIKIT_TEXT_SHAPER_HPP_

#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <list>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "core/font_face.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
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

struct ShapedGlyph {
  uint32_t id = 0;     // The index in the font.
  size_t cluster = 0;  // The byte offset in the text of the grapheme cluster the glyph belongs to.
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
};

// Consecutive code points that are shaped together: one font, script and bidi level.
struct TextItem {
  size_t begin = 0;  // Indices of code points.
  size_t end = 0;
  std::shared_ptr<const FontFace> font{};
  uint32_t script = 0;  // An hb_script_t.
};

// One bidi paragraph, analysed and ready to be cut into lines.
struct ItemizedText {
  DecodedText text{};
  std::vector<TextItem> items{};     // In logical order, covering the text.
  std::vector<uint8_t> levels{};     // The bidi level of each code point.
  std::vector<bool> grapheme_end{};  // Whether a grapheme cluster ends after each code point.
  uint8_t base_level = 0;            // Odd for a right-to-left paragraph.
  std::shared_ptr<const FontFace> primary{};  // What the query matched.
};

// Turns text into glyphs. UI thread only.
//
// No hinting: all lengths are logical pixels and do not depend on the display scale.
class Shaper {
 public:
  // `provider` must outlive the shaper. The cache holds up to `cache_capacity` shaped items.
  explicit Shaper(FontProvider& provider, size_t cache_capacity = 1024);
  Shaper(const Shaper&) = delete;
  Shaper& operator=(const Shaper&) = delete;
  ~Shaper();

  // Splits a paragraph, which has no newlines, into items and picks a font for each grapheme
  // cluster. Fails if the query matches no font.
  std::expected<ItemizedText, Error> Itemize(DecodedText text, const FontQuery& query);

  // Shapes the code points from `begin` to `end` as one line: its runs from left to right.
  std::vector<ShapedRun> ShapeLine(const ItemizedText& text, size_t begin, size_t end, float size);

  // Shapes all of `text`, which has no newlines, as one line.
  std::expected<std::vector<ShapedRun>, Error> Shape(std::string_view text, const FontQuery& query,
                                                     float size);

  // Returns the metrics of `face` at `size`.
  FontMetrics Metrics(const std::shared_ptr<const FontFace>& face, float size);

  // How often an item was found in the cache, and how often it had to be shaped.
  size_t cache_hits() const { return cache_hits_; }
  size_t cache_misses() const { return cache_misses_; }

 private:
  struct Key {
    std::u32string text{};
    uint64_t face = 0;
    float size = 0;
    uint32_t script = 0;
    bool right_to_left = false;

    auto operator<=>(const Key&) const = default;
  };
  struct Entry {
    // Clusters are indices into the key's text, so that equal words anywhere share an entry.
    std::vector<ShapedGlyph> glyphs{};
    std::list<const Key*>::iterator age{};
  };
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
  std::shared_ptr<const FontFace> PickFont(const ItemizedText& text, const FontQuery& query,
                                           std::u32string_view cluster,
                                           const std::shared_ptr<const FontFace>& previous);
  const std::vector<ShapedGlyph>& ShapeCached(Key key);
  std::vector<ShapedGlyph> ShapeUncached(const Key& key);

  FontProvider& provider_;
  size_t cache_capacity_;
  std::map<uint64_t, Font> fonts_;  // By face id.
  std::map<Key, Entry> cache_;
  std::list<const Key*> ages_;  // The most recently used first.
  size_t cache_hits_ = 0;
  size_t cache_misses_ = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_TEXT_SHAPER_HPP_
