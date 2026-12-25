#include "text/text_layout.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>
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
// The width of the stub of a selected line break, in line heights.
constexpr float kBreakStub = 1.0F / 3;

// Returns whether a line may end before the code point at `end`, which is not the first.
bool IsBreakOpportunity(const ItemizedText& text, const std::vector<char>& breaks, size_t end) {
  return end == text.text.code_points.size() ||
         (breaks[end - 1] == LINEBREAK_ALLOWBREAK && text.grapheme_end[end - 1]);
}

// Places a line that starts `before` of its free width, and `indent`, from the edge where it would
// start, with the spaces that end it hanging out at its other side. One that is too wide starts at
// the indent.
void AlignLine(TextLine& line, bool right_to_left, std::optional<float> max_width, float before,
               float indent) {
  line.right_to_left = right_to_left;
  const float free = max_width ? *max_width - indent - line.width : 0;
  const float start = std::max(free, 0.0F) * before;
  line.x = right_to_left ? free - start : indent + start;
  line.runs_x = right_to_left ? line.x - (line.advance - line.width) : line.x;
}

// Returns the code points from `begin` to `end`, with their offsets in the whole text.
DecodedText Slice(const DecodedText& text, size_t begin, size_t end) {
  return {.code_points = text.code_points.substr(begin, end - begin),
          .offsets = {text.offsets.begin() + static_cast<ptrdiff_t>(begin),
                      text.offsets.begin() + static_cast<ptrdiff_t>(end) + 1}};
}

// A grapheme cluster where it stands on its line.
struct Letter {
  size_t begin = 0;  // Bytes of the text.
  size_t end = 0;
  double left = std::numeric_limits<double>::infinity();  // Infinite until a glyph shows it.
  double right = -std::numeric_limits<double>::infinity();
  bool right_to_left = false;
};

// Returns the index of the grapheme cluster that has the byte `offset`, which is on the line.
size_t LetterAt(const std::vector<Letter>& letters, size_t offset) {
  return static_cast<size_t>(std::ranges::upper_bound(letters, offset, {}, &Letter::begin) -
                             letters.begin()) -
         1;
}

// The same, found by going on from the one at `near`: the clusters of a run follow each other.
size_t LetterNear(const std::vector<Letter>& letters, size_t offset, size_t near) {
  while (letters[near].begin > offset) {
    --near;
  }
  while (near + 1 < letters.size() && letters[near + 1].begin <= offset) {
    ++near;
  }
  return near;
}

// Shares the advance of one HarfBuzz cluster, at `x` with the bytes from `begin` to `end`, evenly
// among the grapheme clusters that it has a part of. Returns the index of the first of these, which
// is close to `near`.
size_t PlaceCluster(std::vector<Letter>& letters, size_t near, size_t begin, size_t end, double x,
                    double advance, bool right_to_left) {
  const size_t first = LetterNear(letters, begin, near);
  const size_t last = LetterNear(letters, end - 1, first);
  const size_t count = last - first + 1;
  for (size_t slot = 0; slot < count; ++slot) {  // From left to right.
    Letter& letter = letters[right_to_left ? last - slot : first + slot];
    letter.left =
      std::min(letter.left, x + (advance * static_cast<double>(slot) / static_cast<double>(count)));
    letter.right = std::max(
      letter.right, x + (advance * static_cast<double>(slot + 1) / static_cast<double>(count)));
    // Runs may share a grapheme cluster: its direction is that of its start.
    if (letter.begin >= begin) {
      letter.right_to_left = right_to_left;
    }
  }
  return first;
}

// Returns the grapheme clusters of a line in the order of the text. Made when asked for, so that
// text without a caret costs no more than its boundaries.
std::vector<Letter> PlaceLetters(const TextLine& line) {
  std::vector<Letter> letters;
  letters.reserve(line.end - line.begin);
  for (size_t i = 0; i < line.end - line.begin; ++i) {
    if (line.boundaries[i]) {
      if (!letters.empty()) {
        letters.back().end = line.begin + i;
      }
      letters.push_back({.begin = line.begin + i, .end = line.end});
    }
  }
  double x = line.runs_x;
  for (const ShapedRun& run : line.runs) {
    // The ellipsis of a cut line is not part of the text.
    if (run.begin == line.end) {
      x += run.advance;
      continue;
    }
    const std::vector<ShapedGlyph>& glyphs = run.glyphs;
    size_t near = 0;
    if (!glyphs.empty()) {
      near = LetterAt(letters, glyphs.front().cluster);
    }
    for (size_t first = 0, next = 0; first < glyphs.size(); first = next) {
      double advance = 0;
      for (; next < glyphs.size() && glyphs[next].cluster == glyphs[first].cluster; ++next) {
        advance += glyphs[next].advance;
      }
      // The clusters fall from left to right in a right-to-left run. The first in the text also
      // takes what HarfBuzz left no glyph for before it.
      const bool starts_run = run.right_to_left ? next == glyphs.size() : first == 0;
      const bool ends_run = run.right_to_left ? first == 0 : next == glyphs.size();
      const size_t begin = starts_run ? run.begin : glyphs[first].cluster;
      size_t end = run.end;
      if (!ends_run) {
        end = glyphs[run.right_to_left ? first - 1 : next].cluster;
      }
      near = PlaceCluster(letters, near, begin, end, x, advance, run.right_to_left);
      x += advance;
    }
  }
  // A font without a space glyph gives characters that show nothing no glyph at all.
  double after = line.x;
  for (Letter& letter : letters) {
    if (letter.left > letter.right) {
      letter.left = letter.right = after;
    }
    after = letter.right_to_left ? letter.left : letter.right;
  }
  return letters;
}

// Returns the letter that `x` is on, or the one at that end of the line. None without letters.
std::optional<Letter> LetterAtX(const std::vector<Letter>& letters, float x) {
  if (letters.empty()) {
    return std::nullopt;
  }
  const Letter* leftmost = &letters.front();
  const Letter* rightmost = &letters.front();
  for (const Letter& letter : letters) {
    if (x >= static_cast<float>(letter.left) && x < static_cast<float>(letter.right)) {
      return letter;
    }
    if (letter.left < leftmost->left) {
      leftmost = &letter;
    }
    if (letter.right > rightmost->right) {
      rightmost = &letter;
    }
  }
  return x < static_cast<float>(leftmost->left) ? *leftmost : *rightmost;
}

// Returns the start of the grapheme cluster that has `offset`, kept within the line.
size_t ClusterStart(const TextLine& line, size_t offset) {
  size_t i = std::clamp(offset, line.begin, line.end) - line.begin;
  while (!line.boundaries[i]) {
    --i;
  }
  return line.begin + i;
}

}  // namespace

TextSpan BreakSpan(const TextLine& line) {
  const float stub = (line.ascent + line.descent) * kBreakStub;
  const float x = line.right_to_left ? line.runs_x - stub : line.runs_x + line.advance;
  return {.left = x, .right = x + stub};
}

std::expected<PreparedText, Error> PreparedText::Create(Shaper& shaper, std::string_view text,
                                                        const TextStyle& style) {
  return Create(shaper, text, std::vector<TextStyleRun>{{.style = style}});
}

std::expected<PreparedText, Error> PreparedText::Create(Shaper& shaper, std::string_view text,
                                                        std::vector<TextStyleRun> styles,
                                                        TextDirection direction) {
  const DecodedText decoded = DecodeUtf8(text);
  const std::u32string& code_points = decoded.code_points;
  PreparedText prepared(shaper, std::move(styles));
  for (size_t begin = 0; begin <= code_points.size();) {
    const auto newline = std::find_if(code_points.begin() + static_cast<ptrdiff_t>(begin),
                                      code_points.end(), IsNewline);
    const auto end = static_cast<size_t>(newline - code_points.begin());
    auto itemized = shaper.Itemize(Slice(decoded, begin, end), prepared.styles_, direction);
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
  paragraph.items = shaper_->ShapeItems(paragraph.text);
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

  const auto width = static_cast<float>(paragraph.positions[paragraph.trimmed[text.size()]]);
  natural_width_ = std::max(natural_width_, width);
  const bool first = paragraphs_.empty();
  if (first) {
    first_width_ = width;
  }
  size_t word = 0;  // Where the text after the last break opportunity starts.
  for (size_t end = 1; end <= text.size(); ++end) {
    if (IsBreakOpportunity(paragraph.text, paragraph.breaks, end)) {
      const size_t last = std::max(paragraph.trimmed[end], word);
      const auto length = static_cast<float>(paragraph.positions[last] - paragraph.positions[word]);
      min_width_ = std::max(min_width_, length);
      if (first && word == 0) {
        first_word_ = length;
      }
      word = end;
    }
  }
}

// Returns the places where the line that starts at `begin` may end and should fit, the longest
// last. Never empty: a line takes at least one grapheme cluster, or word if those do not break.
std::vector<size_t> PreparedText::LineEnds(const Paragraph& paragraph, size_t begin,
                                           double max_width, TextWrap wrap) const {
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
  if (wrap == TextWrap::kWords) {
    size_t end = begin + 1;
    while (!IsBreakOpportunity(paragraph.text, paragraph.breaks, end)) {
      ++end;
    }
    return {end};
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
  TextLine line{.begin = offsets[begin],
                .end = offsets[end],
                .runs = shaper_->ShapeLine(paragraph.text, begin, end, &paragraph.items)};
  line.boundaries.resize(line.end - line.begin + 1);
  line.boundaries.front() = true;
  for (size_t i = begin; i < end; ++i) {
    line.boundaries[offsets[i + 1] - line.begin] = paragraph.text.grapheme_end[i];
  }
  line.boundaries.back() = true;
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
    const FontMetrics metrics = shaper_->Metrics(paragraph.text.primary, paragraph.text.size);
    line.ascent = metrics.ascent;
    line.descent = metrics.descent;
  }
  return line;
}

// Returns at most `max_lines` lines, which is not 0; the rest of the paragraph is left out.
std::vector<TextLine> PreparedText::Break(const Paragraph& paragraph,
                                          std::optional<float> max_width, float indent,
                                          size_t max_lines, TextWrap wrap) const {
  const std::u32string& text = paragraph.text.text.code_points;
  std::vector<TextLine> lines;
  if (!max_width || text.empty() || wrap == TextWrap::kNone) {
    lines.push_back(MakeLine(paragraph, 0, text.size()));
    return lines;
  }
  for (size_t begin = 0; begin < text.size() && lines.size() < max_lines;) {
    const double widest =
      static_cast<double>(*max_width) + kTolerance - (lines.empty() ? indent : 0);
    std::vector<size_t> ends = LineEnds(paragraph, begin, widest, wrap);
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

size_t PreparedText::StyleAt(size_t offset) const {
  return static_cast<size_t>(std::ranges::upper_bound(styles_, offset, {}, &TextStyleRun::begin) -
                             styles_.begin()) -
         1;
}

const ShapedRun& PreparedText::Ellipsis(size_t style) const {
  std::optional<ShapedRun>& ellipsis = ellipses_[style];
  if (!ellipsis) {
    ellipsis.emplace();
    const TextStyleRun whole{.style = styles_[style].style};
    // Fails only for a style that no letter has, as the others matched a font for the text.
    if (auto text = shaper_->Itemize(DecodeUtf8("\u2026"), {&whole, 1})) {
      *ellipsis = std::move(shaper_->ShapeLine(*text, 0, 1).front());
    }
  }
  return *ellipsis;
}

float PreparedText::MinWidth(const LineOptions& options) const {
  const float natural = std::max(natural_width_, first_width_ + options.indent);
  if (options.max_lines > 0) {
    return std::min(EllipsisWidth() + std::max(options.indent, 0.0F), natural);
  }
  return options.wrap == TextWrap::kNone ? natural
                                         : std::max(min_width_, first_word_ + options.indent);
}

float PreparedText::EllipsisWidth() const {
  float width = 0;
  for (size_t style = 0; style < styles_.size(); ++style) {
    width = std::max(width, Ellipsis(style).advance);
  }
  return width;
}

// Returns the line from the byte `offset` of the paragraph that shows as much of its text as fits
// before an ellipsis, which has the style of the letter before it. It is not placed yet.
TextLine PreparedText::CutLine(const Paragraph& paragraph, size_t offset,
                               std::optional<float> max_width) const {
  const std::u32string& text = paragraph.text.text.code_points;
  const std::vector<size_t>& offsets = paragraph.text.text.offsets;
  const auto begin =
    static_cast<size_t>(std::ranges::lower_bound(offsets, offset) - offsets.begin());
  // The ellipsis after the code points up to `end`.
  const auto ellipsis_at = [&](size_t end) -> const ShapedRun& {
    return Ellipsis(StyleAt(offsets[end > begin ? end - 1 : begin]));
  };
  const double widest =
    max_width ? *max_width + kTolerance : std::numeric_limits<double>::infinity();
  size_t fits = begin;
  while (fits < text.size() && paragraph.positions[fits + 1] - paragraph.positions[begin] <=
                                 widest - ellipsis_at(fits + 1).advance) {
    ++fits;
  }
  for (;;) {
    size_t end = fits;
    while (end > begin &&
           (!paragraph.text.grapheme_end[end - 1] || IsBreakingSpace(text[end - 1]))) {
      --end;
    }
    TextLine line = MakeLine(paragraph, begin, end);
    ShapedRun ellipsis = ellipsis_at(end);
    // Shaping the part on its own can make it wider than estimated.
    if (end > begin && line.width + ellipsis.advance > widest) {
      fits = end - 1;
      continue;
    }
    ellipsis.begin = line.end;
    ellipsis.end = line.end;
    for (ShapedGlyph& glyph : ellipsis.glyphs) {
      glyph.cluster = line.end;
    }
    line.ascent = std::max(line.ascent, ellipsis.metrics.ascent);
    line.descent = std::max(line.descent, ellipsis.metrics.descent);
    line.width += ellipsis.advance;
    line.advance = line.width;
    line.cut = true;
    // It has the level of the paragraph, so reordering leaves it at the end of the line.
    const bool right_to_left = paragraph.text.base_level % 2 != 0;
    line.runs.insert(right_to_left ? line.runs.begin() : line.runs.end(), std::move(ellipsis));
    return line;
  }
}

TextLayout PreparedText::Wrap(std::optional<float> max_width, const LineOptions& options) const {
  TextLayout layout;
  for (const TextStyleRun& run : styles_) {
    layout.overhang_ = std::max(layout.overhang_, kOverhang * run.style.size);
  }
  float top = 0;
  size_t left = options.max_lines > 0 ? static_cast<size_t>(options.max_lines)
                                      : std::numeric_limits<size_t>::max();
  for (const Paragraph& paragraph : paragraphs_) {
    // Only for the first line of the first paragraph.
    float indent = &paragraph == &paragraphs_.front() ? options.indent : 0;
    std::vector<TextLine> lines = Break(paragraph, max_width, indent, left, options.wrap);
    const auto cut = [&](TextLine& line, float by) {
      line =
        CutLine(paragraph, line.begin, max_width ? std::optional(*max_width - by) : std::nullopt);
    };
    left -= lines.size();
    if (left == 0 && (lines.back().end < paragraph.text.text.offsets.back() ||
                      &paragraph != &paragraphs_.back())) {
      cut(lines.back(), lines.size() == 1 ? indent : 0);
    }
    for (TextLine& line : lines) {
      if (options.max_lines > 0 && options.wrap != TextWrap::kAnywhere && max_width &&
          line.width + indent > *max_width + kTolerance) {
        cut(line, indent);
      }
      AlignLine(line, paragraph.text.base_level % 2 != 0, max_width, options.before, indent);
      if (options.height) {
        SetHeight(line, *options.height, paragraph.text);
      }
      line.baseline = top + line.ascent;
      top = line.baseline + line.descent + (options.height ? 0 : LineGap(line, paragraph.text));
      layout.size_.width = std::max(layout.size_.width, indent + line.width);
      indent = 0;
      layout.size_.height = line.baseline + line.descent;
      layout.lines_.push_back(std::move(line));
    }
    if (left == 0) {
      break;
    }
  }
  layout.next_top_ = top;
  return layout;
}

void PreparedText::SetHeight(TextLine& line, const LineHeight& height,
                             const ItemizedText& paragraph) {
  float size = line.runs.empty() ? paragraph.size : 0;
  for (const ShapedRun& run : line.runs) {
    size = std::max(size, run.size);
  }
  const float wanted = std::max(0.0F, (height.factor * size) + height.pixels);
  const float half = (wanted - line.ascent - line.descent) / 2;
  line.ascent += half;
  line.descent += half;
}

float PreparedText::LineGap(const TextLine& line, const ItemizedText& paragraph) const {
  float gap = 0;
  for (const ShapedRun& run : line.runs) {
    gap = std::max(gap, run.metrics.line_gap);
  }
  return line.runs.empty() ? shaper_->Metrics(paragraph.primary, paragraph.size).line_gap : gap;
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
  const TextColorRun whole{.color = color};
  return GlyphRuns(origin, {&whole, 1}, top, bottom);
}

std::vector<GlyphRun> TextLayout::GlyphRuns(Point origin, std::span<const TextColorRun> colors,
                                            float top, float bottom) const {
  // Returns the index of the color of the byte `offset`.
  const auto color_at = [colors](size_t offset) {
    return static_cast<size_t>(std::ranges::upper_bound(colors, offset, {}, &TextColorRun::begin) -
                               colors.begin()) -
           1;
  };
  std::vector<GlyphRun> runs;
  // Baselines grow from one line to the next. Only where a low line has smaller letters than the
  // one before may they step back, by far less than `overhang_`.
  const float first = top - origin.y - overhang_;
  const float last = bottom - origin.y + overhang_;
  const auto begin = std::ranges::upper_bound(lines_, first, {}, &TextLine::baseline);
  for (const TextLine& line : std::ranges::subrange(begin, lines_.end())) {
    if (line.baseline >= last) {
      break;
    }
    float x = origin.x + line.runs_x;
    for (const ShapedRun& shaped : line.runs) {
      // The ellipsis of a cut line stands for no byte, and goes with the letter before it.
      const bool ellipsis = shaped.begin == shaped.end && shaped.begin > line.begin;
      const size_t first_byte = ellipsis ? shaped.begin - 1 : shaped.begin;
      size_t color = color_at(first_byte);
      const bool one_color =
        ellipsis || color + 1 == colors.size() || colors[color + 1].begin >= shaped.end;
      const auto start_run = [&] {
        return GlyphRun{.font = shaped.font,
                        .size = shaped.size,
                        .origin = {.x = x, .y = origin.y + line.baseline},
                        .color = colors[color].color};
      };
      GlyphRun run = start_run();
      run.glyphs.reserve(shaped.glyphs.size());
      float pen = 0;
      for (const ShapedGlyph& glyph : shaped.glyphs) {
        if (!one_color && color_at(glyph.cluster) != color) {
          color = color_at(glyph.cluster);
          if (!run.glyphs.empty()) {
            runs.push_back(std::move(run));
          }
          run = start_run();
        }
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

float TextLayout::CaretX(size_t offset) const {
  auto line = std::ranges::lower_bound(lines_, offset, {}, &TextLine::end);
  if (line == lines_.end()) {
    --line;
  }
  return CaretX(offset, static_cast<size_t>(line - lines_.begin()));
}

float TextLayout::CaretX(size_t offset, size_t line) const {
  const TextLine& on = lines_[line];
  const std::vector<Letter> letters = PlaceLetters(on);
  if (letters.empty()) {
    return on.x;
  }
  const size_t start = ClusterStart(on, offset);
  if (start == on.end) {
    const Letter& last = letters.back();
    return static_cast<float>(last.right_to_left ? last.left : last.right);
  }
  const Letter& after = letters[LetterAt(letters, start)];
  return static_cast<float>(after.right_to_left ? after.right : after.left);
}

size_t TextLayout::OffsetAt(float x, size_t line) const {
  const std::optional<Letter> letter = LetterAtX(PlaceLetters(lines_[line]), x);
  if (!letter) {
    return lines_[line].begin;
  }
  // As floats, like the positions that CaretX returns.
  const bool left = x < (static_cast<float>(letter->left) + static_cast<float>(letter->right)) / 2;
  return left == letter->right_to_left ? letter->end : letter->begin;
}

size_t TextLayout::ClusterAt(float x, size_t line) const {
  const std::optional<Letter> letter = LetterAtX(PlaceLetters(lines_[line]), x);
  return letter ? letter->begin : lines_[line].begin;
}

std::vector<TextSpan> TextLayout::SelectionSpans(size_t begin, size_t end, size_t line) const {
  const size_t from = ClusterStart(lines_[line], begin);
  const size_t to = ClusterStart(lines_[line], end);
  std::vector<Letter> letters = PlaceLetters(lines_[line]);
  std::erase_if(letters, [from, to](const Letter& letter) {
    return letter.begin < from || letter.begin >= to || letter.left >= letter.right;
  });
  std::ranges::sort(letters, {}, &Letter::left);
  std::vector<TextSpan> spans;
  for (const Letter& letter : letters) {
    const auto left = static_cast<float>(letter.left);
    const auto right = static_cast<float>(letter.right);
    if (!spans.empty() && left <= spans.back().right + kTolerance) {
      spans.back().right = std::max(spans.back().right, right);
    } else {
      spans.push_back({.left = left, .right = right});
    }
  }
  return spans;
}

}  // namespace mimikit
