#include "text/text_layout.hpp"

#include <algorithm>
#include <ranges>
#include <string>
#include <utility>

#include <linebreak.h>

namespace mimikit {
namespace {

// How much wider than asked a line may be, so that rounding does not wrap text laid out at its own
// width.
constexpr float kTolerance = 1.0F / 64;

// How far from its baseline the ink of a line may reach, in font sizes. More than the line's ascent
// and descent, as stacked marks reach past them; as much as the renderer allows outside of a clip.
constexpr float kOverhang = 3;

bool IsNewline(char32_t c) {
  return (c >= '\n' && c <= '\r') || c == 0x85 || c == 0x2028 || c == 0x2029;
}

// Returns whether a line may end before the code point at `end`, which is not the first.
bool IsBreakOpportunity(const ItemizedText& text, const std::vector<char>& breaks, size_t end) {
  return end == text.text.code_points.size() ||
         (breaks[end - 1] == LINEBREAK_ALLOWBREAK && text.grapheme_end[end - 1]);
}

// Puts a right-to-left line against the right edge and its hanging spaces left of it.
void AlignLine(TextLine& line, bool right_to_left, std::optional<float> max_width) {
  if (!right_to_left) {
    return;
  }
  line.x = max_width ? *max_width - line.width : 0;
  line.runs_x = line.x - (line.advance - line.width);
}

// Returns the code points from `begin` to `end`, with their offsets in the whole text.
DecodedText Slice(const DecodedText& text, size_t begin, size_t end) {
  return {.code_points = text.code_points.substr(begin, end - begin),
          .offsets = {text.offsets.begin() + static_cast<ptrdiff_t>(begin),
                      text.offsets.begin() + static_cast<ptrdiff_t>(end) + 1}};
}

}  // namespace

std::expected<PreparedText, Error> PreparedText::Create(Shaper& shaper, std::string_view text,
                                                        const TextStyle& style) {
  const DecodedText decoded = DecodeUtf8(text);
  const std::u32string& code_points = decoded.code_points;
  PreparedText prepared(shaper, style);
  for (size_t begin = 0; begin <= code_points.size();) {
    const auto newline = std::find_if(code_points.begin() + static_cast<ptrdiff_t>(begin),
                                      code_points.end(), IsNewline);
    const auto end = static_cast<size_t>(newline - code_points.begin());
    auto itemized = shaper.Itemize(Slice(decoded, begin, end), style.font);
    if (!itemized) {
      return std::unexpected(itemized.error());
    }
    Paragraph paragraph{.text = *std::move(itemized)};
    prepared.Measure(paragraph);
    prepared.paragraphs_.push_back(std::move(paragraph));
    // One past the end of the text stops the loop; a newline at the end leaves an empty paragraph.
    begin = end + 1;
    if (code_points.substr(end, 2) == U"\r\n") {
      ++begin;
    }
  }
  return prepared;
}

void PreparedText::Measure(Paragraph& paragraph) {
  const std::u32string& text = paragraph.text.text.code_points;
  const std::vector<size_t>& offsets = paragraph.text.text.offsets;
  paragraph.items = shaper_->ShapeItems(paragraph.text, style_.size);
  paragraph.positions.resize(text.size() + 1);
  for (const std::vector<ShapedGlyph>& glyphs : paragraph.items) {
    for (const ShapedGlyph& glyph : glyphs) {
      const auto at = std::ranges::lower_bound(offsets, glyph.cluster);
      paragraph.positions[at - offsets.begin() + 1] += glyph.advance;
    }
  }
  paragraph.trimmed.resize(text.size() + 1);
  for (size_t i = 1; i <= text.size(); ++i) {
    paragraph.positions[i] += paragraph.positions[i - 1];
    paragraph.trimmed[i] = IsBreakingSpace(text[i - 1]) ? paragraph.trimmed[i - 1] : i;
  }
  paragraph.breaks.resize(text.size());
  if (!text.empty()) {
    set_linebreaks_utf32(reinterpret_cast<const utf32_t*>(text.data()), text.size(), "",
                         paragraph.breaks.data());
  }

  natural_width_ = std::max(
    natural_width_, static_cast<float>(paragraph.positions[paragraph.trimmed[text.size()]]));
  size_t word = 0;  // Where the text after the last break opportunity starts.
  for (size_t end = 1; end <= text.size(); ++end) {
    if (IsBreakOpportunity(paragraph.text, paragraph.breaks, end)) {
      const size_t last = std::max(paragraph.trimmed[end], word);
      min_width_ = std::max(
        min_width_, static_cast<float>(paragraph.positions[last] - paragraph.positions[word]));
      word = end;
    }
  }
}

// Returns the places where the line that starts at `begin` may end and should fit, the longest
// last. Never empty: a line takes at least one grapheme cluster.
std::vector<size_t> PreparedText::LineEnds(const Paragraph& paragraph, size_t begin,
                                           double max_width) const {
  const std::u32string& text = paragraph.text.text.code_points;
  const auto fits = [&](size_t end) {
    const size_t last = std::max(paragraph.trimmed[end], begin);
    return paragraph.positions[last] - paragraph.positions[begin] <= max_width;
  };
  std::vector<size_t> ends;
  for (size_t end = begin + 1; end <= text.size(); ++end) {
    const bool opportunity = IsBreakOpportunity(paragraph.text, paragraph.breaks, end);
    // Past a character that is too far right, nothing fits: stop there, as the next break may be
    // far away.
    if ((opportunity || paragraph.trimmed[end] == end) && !fits(end)) {
      break;
    }
    if (opportunity) {
      ends.push_back(end);
    }
  }
  if (!ends.empty()) {
    return ends;
  }
  // The first word alone is too wide, so it breaks between grapheme clusters.
  for (size_t end = begin + 1; end <= text.size(); ++end) {
    if (!paragraph.text.grapheme_end[end - 1]) {
      continue;
    }
    if (!ends.empty() && !fits(end)) {
      break;
    }
    ends.push_back(end);
  }
  return ends;
}

// Shapes and measures the code points from `begin` to `end`. The line is not placed yet.
TextLine PreparedText::MakeLine(const Paragraph& paragraph, size_t begin, size_t end) const {
  const std::vector<size_t>& offsets = paragraph.text.text.offsets;
  TextLine line{
    .begin = offsets[begin],
    .end = offsets[end],
    .runs = shaper_->ShapeLine(paragraph.text, begin, end, style_.size, &paragraph.items)};
  const size_t spaces = offsets[std::max(paragraph.trimmed[end], begin)];
  // Doubles, like the positions that these are compared with.
  double width = 0;
  double advance = 0;
  for (const ShapedRun& run : line.runs) {
    line.ascent = std::max(line.ascent, run.metrics.ascent);
    line.descent = std::max(line.descent, run.metrics.descent);
    for (const ShapedGlyph& glyph : run.glyphs) {
      advance += glyph.advance;
      if (glyph.cluster < spaces) {
        width += glyph.advance;
      }
    }
  }
  line.width = static_cast<float>(width);
  line.advance = static_cast<float>(advance);
  if (line.runs.empty()) {
    const FontMetrics metrics = shaper_->Metrics(paragraph.text.primary, style_.size);
    line.ascent = metrics.ascent;
    line.descent = metrics.descent;
  }
  return line;
}

std::vector<TextLine> PreparedText::Break(const Paragraph& paragraph,
                                          std::optional<float> max_width) const {
  const std::u32string& text = paragraph.text.text.code_points;
  std::vector<TextLine> lines;
  if (!max_width || text.empty()) {
    lines.push_back(MakeLine(paragraph, 0, text.size()));
    return lines;
  }
  const double widest = static_cast<double>(*max_width) + kTolerance;
  for (size_t begin = 0; begin < text.size();) {
    std::vector<size_t> ends = LineEnds(paragraph, begin, widest);
    size_t end = 0;
    TextLine line;
    // Shaping a part on its own can make it wider than it was in the whole paragraph.
    do {
      end = ends.back();
      ends.pop_back();
      // Spaces never start the next line, unless a mark makes one part of a grapheme cluster.
      while (end < text.size() && IsBreakingSpace(text[end]) && paragraph.text.grapheme_end[end]) {
        ++end;
      }
      line = MakeLine(paragraph, begin, end);
    } while (line.width > widest && !ends.empty());
    lines.push_back(std::move(line));
    begin = end;
  }
  return lines;
}

TextLayout PreparedText::Wrap(std::optional<float> max_width) const {
  TextLayout layout;
  layout.overhang_ = kOverhang * style_.size;
  float top = 0;
  for (const Paragraph& paragraph : paragraphs_) {
    for (TextLine& line : Break(paragraph, max_width)) {
      AlignLine(line, paragraph.text.base_level % 2 != 0, max_width);
      line.baseline = top + line.ascent;
      top = line.baseline + line.descent + LineGap(line, paragraph.text.primary);
      layout.size_.width = std::max(layout.size_.width, line.width);
      layout.size_.height = line.baseline + line.descent;
      layout.lines_.push_back(std::move(line));
    }
  }
  return layout;
}

float PreparedText::LineGap(const TextLine& line,
                            const std::shared_ptr<const FontFace>& primary) const {
  float gap = 0;
  for (const ShapedRun& run : line.runs) {
    gap = std::max(gap, run.metrics.line_gap);
  }
  return line.runs.empty() ? shaper_->Metrics(primary, style_.size).line_gap : gap;
}

std::expected<TextLayout, Error> TextLayout::Create(Shaper& shaper, std::string_view text,
                                                    const TextStyle& style,
                                                    std::optional<float> max_width) {
  const auto prepared = PreparedText::Create(shaper, text, style);
  if (!prepared) {
    return std::unexpected(prepared.error());
  }
  return prepared->Wrap(max_width);
}

std::vector<GlyphRun> TextLayout::GlyphRuns(Point origin, Color color, float top,
                                            float bottom) const {
  std::vector<GlyphRun> runs;
  // Baselines only grow from one line to the next.
  const float first = top - origin.y - overhang_;
  const float last = bottom - origin.y + overhang_;
  const auto begin = std::ranges::upper_bound(lines_, first, {}, &TextLine::baseline);
  for (const TextLine& line : std::ranges::subrange(begin, lines_.end())) {
    if (line.baseline >= last) {
      break;
    }
    float x = origin.x + line.runs_x;
    for (const ShapedRun& shaped : line.runs) {
      GlyphRun run{.font = shaped.font,
                   .size = shaped.size,
                   .origin = {.x = x, .y = origin.y + line.baseline},
                   .color = color};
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
