#include "text/document_layout.hpp"

#include <algorithm>
#include <iterator>
#include <ranges>
#include <utility>

namespace mimikit {
namespace {

// The width of the stub of a selected line break, in line heights.
constexpr float kBreakStub = 1.0F / 3;

std::vector<std::string_view> SplitParagraphs(std::string_view text) {
  std::vector<std::string_view> paragraphs;
  for (size_t begin = 0;;) {
    const size_t end = std::min(text.find('\n', begin), text.size());
    paragraphs.push_back(text.substr(begin, end - begin));
    if (end == text.size()) {
      return paragraphs;
    }
    begin = end + 1;
  }
}

float LineTop(const TextLine& line) { return line.baseline - line.ascent; }

// The last line of `layout` that starts at or above `y`, or the first one.
size_t LineIn(const TextLayout& layout, float y) {
  const auto after = std::ranges::upper_bound(layout.lines(), y, {}, LineTop);
  return after == layout.lines().begin() ? 0
                                         : static_cast<size_t>(after - layout.lines().begin()) - 1;
}

}  // namespace

std::expected<DocumentLayout, Error> DocumentLayout::Create(Shaper& shaper, std::string_view text,
                                                            const TextStyle& style,
                                                            std::optional<float> max_width) {
  DocumentLayout layout(shaper);
  if (const auto updated = layout.Update(text, style, max_width); !updated) {
    return std::unexpected(updated.error());
  }
  return layout;
}

std::expected<size_t, Error> DocumentLayout::Update(std::string_view text, const TextStyle& style,
                                                    std::optional<float> max_width) {
  const bool restyled = style != style_;
  const bool rewraps = max_width != max_width_;
  if (!paragraphs_.empty() && !restyled && !rewraps && text == text_) {
    return 0;
  }
  const std::vector<std::string_view> parts = SplitParagraphs(text);

  // How many paragraphs stay at the start and at the end.
  size_t head = 0;
  size_t tail = 0;
  if (!restyled) {
    const auto same = [&](size_t old, size_t now) {
      const Paragraph& paragraph = paragraphs_[old];
      return std::string_view(text_).substr(paragraph.begin, paragraph.size) == parts[now];
    };
    const size_t shared = std::min(paragraphs_.size(), parts.size());
    while (head < shared && same(head, head)) {
      ++head;
    }
    while (tail < shared - head && same(paragraphs_.size() - 1 - tail, parts.size() - 1 - tail)) {
      ++tail;
    }
  }

  // Everything that can fail comes before the first change.
  std::vector<Paragraph> fresh;
  fresh.reserve(parts.size() - head - tail);
  for (size_t i = head; i < parts.size() - tail; ++i) {
    auto prepared = PreparedText::Create(*shaper_, parts[i], style);
    if (!prepared) {
      return std::unexpected(prepared.error());
    }
    TextLayout layout = prepared->Wrap(max_width);
    fresh.push_back(
      {.prepared = *std::move(prepared), .layout = std::move(layout), .size = parts[i].size()});
  }
  const size_t prepared_count = fresh.size();

  const auto from = paragraphs_.begin() + static_cast<ptrdiff_t>(head);
  const auto to = paragraphs_.end() - static_cast<ptrdiff_t>(tail);
  if (rewraps) {
    for (auto kept : {std::ranges::subrange(paragraphs_.begin(), from),
                      std::ranges::subrange(to, paragraphs_.end())}) {
      for (Paragraph& paragraph : kept) {
        paragraph.layout = paragraph.prepared.Wrap(max_width);
      }
    }
  }
  // In place as far as possible: most edits replace one paragraph by one, and then those after it
  // do not move.
  const auto common = std::min(to - from, static_cast<ptrdiff_t>(fresh.size()));
  const auto added = fresh.begin() + common;
  std::move(fresh.begin(), added, from);
  paragraphs_.insert(paragraphs_.erase(from + common, to), std::make_move_iterator(added),
                     std::make_move_iterator(fresh.end()));
  text_ = text;
  style_ = style;
  max_width_ = max_width;
  Reposition();
  return prepared_count;
}

void DocumentLayout::Reposition() {
  size_t begin = 0;
  size_t first_line = 0;
  double top = 0;
  float width = 0;
  for (Paragraph& paragraph : paragraphs_) {
    paragraph.begin = begin;
    paragraph.first_line = first_line;
    paragraph.top = top;
    begin += paragraph.size + 1;
    first_line += paragraph.layout.lines().size();
    top += paragraph.layout.next_top();
    width = std::max(width, paragraph.layout.size().width);
  }
  line_count_ = first_line;
  const Paragraph& last = paragraphs_.back();
  size_ = {.width = width, .height = static_cast<float>(last.top + last.layout.size().height)};
}

const DocumentLayout::Paragraph& DocumentLayout::ParagraphOfLine(size_t line) const {
  return *std::prev(std::ranges::upper_bound(paragraphs_, line, {}, &Paragraph::first_line));
}

std::vector<DocumentLayout::Paragraph>::const_iterator DocumentLayout::ParagraphAt(float y) const {
  const auto after = std::ranges::upper_bound(paragraphs_, y, {}, &Paragraph::top);
  return after == paragraphs_.begin() ? after : std::prev(after);
}

DocumentLine DocumentLayout::Line(size_t line) const {
  const Paragraph& paragraph = ParagraphOfLine(line);
  const TextLine& found = paragraph.layout.lines()[line - paragraph.first_line];
  return {.begin = paragraph.begin + found.begin,
          .end = paragraph.begin + found.end,
          .top = static_cast<float>(paragraph.top + LineTop(found)),
          .height = found.ascent + found.descent,
          .baseline = static_cast<float>(paragraph.top + found.baseline)};
}

size_t DocumentLayout::LineAt(float y) const {
  const auto paragraph = ParagraphAt(y);
  return paragraph->first_line + LineIn(paragraph->layout, static_cast<float>(y - paragraph->top));
}

DocumentCaret DocumentLayout::Caret(size_t offset, Affinity affinity) const {
  offset = std::min(offset, text_.size());
  const Paragraph& paragraph =
    *std::prev(std::ranges::upper_bound(paragraphs_, offset, {}, &Paragraph::begin));
  const size_t local = offset - paragraph.begin;
  const std::span<const TextLine> lines = paragraph.layout.lines();
  // The first line that ends at or after the offset, or the next one if that starts there too.
  auto line =
    static_cast<size_t>(std::ranges::lower_bound(lines, local, {}, &TextLine::end) - lines.begin());
  line = std::min(line, lines.size() - 1);
  if (affinity == Affinity::kDownstream && line + 1 < lines.size() &&
      lines[line + 1].begin == local) {
    ++line;
  }
  return {.line = paragraph.first_line + line, .x = paragraph.layout.CaretX(local, line)};
}

DocumentPosition DocumentLayout::PositionOnLine(float x, size_t line) const {
  const Paragraph& paragraph = ParagraphOfLine(line);
  const size_t index = line - paragraph.first_line;
  const size_t local = paragraph.layout.OffsetAt(x, index);
  const std::span<const TextLine> lines = paragraph.layout.lines();
  const bool wraps_there = index + 1 < lines.size() && lines[index + 1].begin == local;
  return {.offset = paragraph.begin + local,
          .affinity = wraps_there ? Affinity::kUpstream : Affinity::kDownstream};
}

size_t DocumentLayout::ClusterAt(Point point) const {
  const size_t line = LineAt(point.y);
  const Paragraph& paragraph = ParagraphOfLine(line);
  return paragraph.begin + paragraph.layout.ClusterAt(point.x, line - paragraph.first_line);
}

std::vector<Rect> DocumentLayout::SelectionRects(size_t begin, size_t end, float top,
                                                 float bottom) const {
  std::vector<Rect> rects;
  if (begin >= end) {
    return rects;
  }
  for (auto paragraph = ParagraphAt(top); paragraph != paragraphs_.end(); ++paragraph) {
    if (paragraph->top >= bottom || paragraph->begin >= end) {
      break;
    }
    if (paragraph->begin + paragraph->size < begin) {
      continue;
    }
    // The part of the selection in the paragraph, in its own offsets.
    const size_t from = std::max(begin, paragraph->begin) - paragraph->begin;
    const size_t to = end - paragraph->begin;
    const std::span<const TextLine> lines = paragraph->layout.lines();
    for (size_t i = LineIn(paragraph->layout, static_cast<float>(top - paragraph->top));
         i < lines.size(); ++i) {
      const TextLine& line = lines[i];
      const auto y = static_cast<float>(paragraph->top + LineTop(line));
      const float height = line.ascent + line.descent;
      if (y >= bottom) {
        break;
      }
      if (y + height <= top) {
        continue;
      }
      if (from < line.end && to > line.begin) {
        for (const TextSpan& span : paragraph->layout.SelectionSpans(from, to, i)) {
          rects.push_back(
            {.x = span.left, .y = y, .width = span.right - span.left, .height = height});
        }
      }
      // The '\n' after the last line of every paragraph but the last.
      if (i + 1 == lines.size() && std::next(paragraph) != paragraphs_.end() && from <= line.end &&
          to > line.end) {
        const float stub = height * kBreakStub;
        const float x = line.right_to_left ? line.runs_x - stub : line.runs_x + line.advance;
        rects.push_back({.x = x, .y = y, .width = stub, .height = height});
      }
    }
  }
  return rects;
}

std::vector<GlyphRun> DocumentLayout::GlyphRuns(Point origin, Color color, float top,
                                                float bottom) const {
  std::vector<GlyphRun> runs;
  // The range in the layout's coordinates.
  const float first = top - origin.y;
  const float last = bottom - origin.y;
  const auto ink_end = [](const Paragraph& paragraph) {
    return paragraph.top + paragraph.layout.size().height + paragraph.layout.overhang();
  };
  for (auto paragraph = std::ranges::upper_bound(paragraphs_, first, {}, ink_end);
       paragraph != paragraphs_.end() && paragraph->top - paragraph->layout.overhang() < last;
       ++paragraph) {
    const Point at{.x = origin.x, .y = static_cast<float>(origin.y + paragraph->top)};
    std::ranges::move(paragraph->layout.GlyphRuns(at, color, top, bottom),
                      std::back_inserter(runs));
  }
  return runs;
}

}  // namespace mimikit
