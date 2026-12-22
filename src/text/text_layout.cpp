#include "text/text_layout.hpp"

#include <algorithm>
#include <string>
#include <utility>

#include <linebreak.h>

namespace mimikit {
namespace {

// How much wider than asked a line may be, so that rounding does not wrap text laid out at its own
// width.
constexpr float kTolerance = 1.0F / 64;

bool IsNewline(char32_t c) {
  return (c >= '\n' && c <= '\r') || c == 0x85 || c == 0x2028 || c == 0x2029;
}

// Returns where the spaces that end the range from `begin` to `end` start.
size_t TrimSpaces(std::u32string_view text, size_t begin, size_t end) {
  while (end > begin && IsBreakingSpace(text[end - 1])) {
    --end;
  }
  return end;
}

// Cuts one paragraph into lines.
class LineBreaker {
 public:
  LineBreaker(Shaper& shaper, const ItemizedText& paragraph, float size, float max_width)
      : paragraph_(paragraph),
        max_width_(static_cast<double>(max_width) + kTolerance),
        positions_(paragraph.text.code_points.size() + 1),
        breaks_(paragraph.text.code_points.size()) {
    const std::u32string& text = paragraph.text.code_points;
    set_linebreaks_utf32(reinterpret_cast<const utf32_t*>(text.data()), text.size(), "",
                         breaks_.data());
    // The width of the text before each code point, from the paragraph shaped as one line.
    const std::vector<size_t>& offsets = paragraph.text.offsets;
    for (const ShapedRun& run : shaper.ShapeLine(paragraph, 0, text.size(), size)) {
      for (const ShapedGlyph& glyph : run.glyphs) {
        const auto at = std::ranges::lower_bound(offsets, glyph.cluster);
        positions_[at - offsets.begin() + 1] += glyph.advance;
      }
    }
    for (size_t i = 1; i < positions_.size(); ++i) {
      positions_[i] += positions_[i - 1];
    }
  }

  // Returns the places where the line that starts at `begin` may end and should fit, the longest
  // last. Never empty: a line takes at least one grapheme cluster.
  std::vector<size_t> Ends(size_t begin) const {
    const std::u32string& text = paragraph_.text.code_points;
    std::vector<size_t> ends;
    for (size_t end = begin + 1; end <= text.size(); ++end) {
      if (end < text.size() &&
          (breaks_[end - 1] != LINEBREAK_ALLOWBREAK || !paragraph_.grapheme_end[end - 1])) {
        continue;
      }
      if (!Fits(begin, end)) {
        break;
      }
      ends.push_back(end);
    }
    if (!ends.empty()) {
      return ends;
    }
    // The first word alone is too wide, so it breaks between grapheme clusters.
    for (size_t end = begin + 1; end <= text.size(); ++end) {
      if (!paragraph_.grapheme_end[end - 1]) {
        continue;
      }
      if (!ends.empty() && !Fits(begin, end)) {
        break;
      }
      ends.push_back(end);
    }
    return ends;
  }

 private:
  bool Fits(size_t begin, size_t end) const {
    return positions_[TrimSpaces(paragraph_.text.code_points, begin, end)] - positions_[begin] <=
           max_width_;
  }

  const ItemizedText& paragraph_;
  double max_width_;
  std::vector<double> positions_;  // Float would be off by pixels far into a long paragraph.
  std::vector<char> breaks_;
};

// Shapes and measures the code points from `begin` to `end`. The line is not placed yet.
TextLine MakeLine(Shaper& shaper, const ItemizedText& paragraph, size_t begin, size_t end,
                  float size) {
  const std::vector<size_t>& offsets = paragraph.text.offsets;
  TextLine line{.begin = offsets[begin],
                .end = offsets[end],
                .runs = shaper.ShapeLine(paragraph, begin, end, size)};
  const size_t spaces = offsets[TrimSpaces(paragraph.text.code_points, begin, end)];
  for (const ShapedRun& run : line.runs) {
    line.ascent = std::max(line.ascent, run.metrics.ascent);
    line.descent = std::max(line.descent, run.metrics.descent);
    for (const ShapedGlyph& glyph : run.glyphs) {
      if (glyph.cluster < spaces) {
        line.width += glyph.advance;
      }
    }
  }
  if (line.runs.empty()) {
    const FontMetrics metrics = shaper.Metrics(paragraph.primary, size);
    line.ascent = metrics.ascent;
    line.descent = metrics.descent;
  }
  return line;
}

float LineGap(Shaper& shaper, const ItemizedText& paragraph, const TextLine& line, float size) {
  float gap = 0;
  for (const ShapedRun& run : line.runs) {
    gap = std::max(gap, run.metrics.line_gap);
  }
  return line.runs.empty() ? shaper.Metrics(paragraph.primary, size).line_gap : gap;
}

// Puts a right-to-left line against the right edge and its hanging spaces left of it.
void AlignLine(TextLine& line, bool right_to_left, std::optional<float> max_width) {
  if (!right_to_left) {
    return;
  }
  line.x = max_width ? *max_width - line.width : 0;
  float advance = 0;
  for (const ShapedRun& run : line.runs) {
    advance += run.advance;
  }
  line.runs_x = line.x - (advance - line.width);
}

std::vector<TextLine> BreakParagraph(Shaper& shaper, const ItemizedText& paragraph, float size,
                                     std::optional<float> max_width) {
  const std::u32string& text = paragraph.text.code_points;
  std::vector<TextLine> lines;
  if (!max_width || text.empty()) {
    lines.push_back(MakeLine(shaper, paragraph, 0, text.size(), size));
    return lines;
  }
  const LineBreaker breaker(shaper, paragraph, size, *max_width);
  for (size_t begin = 0; begin < text.size();) {
    std::vector<size_t> ends = breaker.Ends(begin);
    size_t end = 0;
    TextLine line;
    // Shaping a part on its own can make it wider than it was in the whole paragraph.
    do {
      end = ends.back();
      ends.pop_back();
      // Spaces never start the next line, unless a mark makes one part of a grapheme cluster.
      while (end < text.size() && IsBreakingSpace(text[end]) && paragraph.grapheme_end[end]) {
        ++end;
      }
      line = MakeLine(shaper, paragraph, begin, end, size);
    } while (line.width > *max_width + kTolerance && !ends.empty());
    lines.push_back(std::move(line));
    begin = end;
  }
  return lines;
}

// Returns the code points from `begin` to `end`, with their offsets in the whole text.
DecodedText Slice(const DecodedText& text, size_t begin, size_t end) {
  return {.code_points = text.code_points.substr(begin, end - begin),
          .offsets = {text.offsets.begin() + static_cast<ptrdiff_t>(begin),
                      text.offsets.begin() + static_cast<ptrdiff_t>(end) + 1}};
}

}  // namespace

std::expected<TextLayout, Error> TextLayout::Create(Shaper& shaper, std::string_view text,
                                                    const TextStyle& style,
                                                    std::optional<float> max_width) {
  const DecodedText decoded = DecodeUtf8(text);
  const std::u32string& code_points = decoded.code_points;
  TextLayout layout;
  layout.color_ = style.color;
  float top = 0;
  for (size_t begin = 0; begin <= code_points.size();) {
    const auto newline = std::find_if(code_points.begin() + static_cast<ptrdiff_t>(begin),
                                      code_points.end(), IsNewline);
    const auto end = static_cast<size_t>(newline - code_points.begin());
    auto paragraph = shaper.Itemize(Slice(decoded, begin, end), style.font);
    if (!paragraph) {
      return std::unexpected(paragraph.error());
    }
    for (TextLine& line : BreakParagraph(shaper, *paragraph, style.size, max_width)) {
      AlignLine(line, paragraph->base_level % 2 != 0, max_width);
      line.baseline = top + line.ascent;
      top = line.baseline + line.descent + LineGap(shaper, *paragraph, line, style.size);
      layout.size_.width = std::max(layout.size_.width, line.width);
      layout.size_.height = line.baseline + line.descent;
      layout.lines_.push_back(std::move(line));
    }
    // One past the end of the text stops the loop; a newline at the end leaves an empty paragraph.
    begin = end + 1;
    if (code_points.substr(end, 2) == U"\r\n") {
      ++begin;
    }
  }
  return layout;
}

std::vector<GlyphRun> TextLayout::GlyphRuns(Point origin) const {
  std::vector<GlyphRun> runs;
  for (const TextLine& line : lines_) {
    float x = origin.x + line.runs_x;
    for (const ShapedRun& shaped : line.runs) {
      GlyphRun run{.font = shaped.font,
                   .size = shaped.size,
                   .origin = {.x = x, .y = origin.y + line.baseline},
                   .color = color_};
      run.glyphs.reserve(shaped.glyphs.size());
      float pen = 0;
      for (const ShapedGlyph& glyph : shaped.glyphs) {
        run.glyphs.push_back(
          {.id = glyph.id, .position = {.x = pen + glyph.offset.x, .y = glyph.offset.y}});
        pen += glyph.advance;
      }
      runs.push_back(std::move(run));
      x += shaped.advance;
    }
  }
  return runs;
}

}  // namespace mimikit
