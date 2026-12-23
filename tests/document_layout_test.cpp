#include "text/document_layout.hpp"

#include <cstddef>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include <doctest/doctest.h>

#include "test_fonts.hpp"
#include "text/unicode.hpp"

namespace mimikit {
namespace {

TextStyle Style() { return {.size = 20}; }

Shaper& TestShaper() {
  static Shaper& shaper = *new Shaper(TestFonts());
  return shaper;
}

DocumentLayout Layout(std::string_view text, std::optional<float> max_width = std::nullopt) {
  auto layout = DocumentLayout::Create(TestShaper(), text, Style(), max_width);
  REQUIRE(layout.has_value());
  return *std::move(layout);
}

size_t Update(DocumentLayout& layout, std::string_view text,
              std::optional<float> max_width = std::nullopt, const TextStyle& style = Style()) {
  const auto prepared = layout.Update(text, style, max_width);
  REQUIRE(prepared.has_value());
  return *prepared;
}

float Width(std::string_view text) { return Layout(text).size().width; }

std::vector<std::string> Lines(std::string_view text, const DocumentLayout& layout) {
  std::vector<std::string> lines;
  for (size_t i = 0; i < layout.line_count(); ++i) {
    const DocumentLine line = layout.Line(i);
    lines.emplace_back(text.substr(line.begin, line.end - line.begin));
  }
  return lines;
}

using Strings = std::vector<std::string>;

// Checks that `layout` shows `text` where one TextLayout of the whole of it would.
void CheckAsWhole(const DocumentLayout& layout, std::string_view text,
                  std::optional<float> max_width) {
  const auto whole = TextLayout::Create(TestShaper(), text, Style(), max_width);
  REQUIRE(whole.has_value());
  REQUIRE(layout.line_count() == whole->lines().size());
  CHECK(layout.size().width == doctest::Approx(whole->size().width));
  CHECK(layout.size().height == doctest::Approx(whole->size().height));
  for (size_t i = 0; i < layout.line_count(); ++i) {
    const DocumentLine line = layout.Line(i);
    const TextLine& expected = whole->lines()[i];
    CHECK(line.begin == expected.begin);
    CHECK(line.end == expected.end);
    CHECK(line.top == doctest::Approx(expected.baseline - expected.ascent));
    CHECK(line.height == doctest::Approx(expected.ascent + expected.descent));
    CHECK(layout.Caret(line.end, Affinity::kUpstream).x ==
          doctest::Approx(whole->CaretX(line.end, i)));
  }
  const std::vector<GlyphRun> runs = layout.GlyphRuns({.x = 3, .y = 5}, Color{});
  const std::vector<GlyphRun> expected = whole->GlyphRuns({.x = 3, .y = 5}, Color{});
  REQUIRE(runs.size() == expected.size());
  for (size_t i = 0; i < runs.size(); ++i) {
    CHECK(runs[i].origin.x == doctest::Approx(expected[i].origin.x));
    CHECK(runs[i].origin.y == doctest::Approx(expected[i].origin.y));
    CHECK(runs[i].glyphs.size() == expected[i].glyphs.size());
  }
}

// Paragraphs of several scripts and heights, with empty ones.
const std::string_view kMixed =
  "Ti\u1EBFng Vi\u1EC7t c\u00F3 d\u1EA5u\n\nTie\u0302\u0301ng Vie\u0323\u0302t "
  "\U0001F600 xin ch\u00E0o\n\u0628\u062A \u0628\u062A \u0628\u062A\nmmmmmmmmmmmmmmmmmmmm\n";

TEST_CASE("a document is laid out as one layout of the whole text would be") {
  for (const std::optional<float> width :
       {std::optional<float>{}, std::optional<float>{90}, std::optional<float>{200}}) {
    for (const std::string_view text : {kMixed, std::string_view(), std::string_view("\n\n"),
                                        std::string_view("a"), std::string_view("\nb")}) {
      CheckAsWhole(Layout(text, width), text, width);
    }
  }
}

TEST_CASE("an empty document has a line, and so does what follows its last line break") {
  const DocumentLayout empty = Layout("");
  CHECK(empty.line_count() == 1);
  CHECK(empty.size().height == doctest::Approx(empty.Line(0).height));
  CHECK(Lines("a\n", Layout("a\n")) == Strings{"a", ""});
  CHECK(Lines("\n", Layout("\n")) == Strings{"", ""});
}

TEST_CASE("only the paragraphs that change are prepared") {
  std::string text = "m\u1ED9t\nhai\nba\nb\u1ED1n";
  DocumentLayout layout = Layout(text);
  CHECK(Update(layout, text) == 0);
  text.insert(text.find("hai"), "x");
  CHECK(Update(layout, text) == 1);
  text.insert(text.find("xhai"), "\n");  // An empty paragraph.
  CHECK(Update(layout, text) == 1);
  text.erase(text.find("\nba"), 1);  // Joins two paragraphs.
  CHECK(Update(layout, text) == 1);
  CHECK(Lines(text, layout) == Strings{"m\u1ED9t", "", "xhaiba", "b\u1ED1n"});
  text.erase(text.find("\n\n"), 1);  // Removes the empty one.
  CHECK(Update(layout, text) == 0);
  CHECK(layout.line_count() == 3);
  text += '\n';
  CHECK(Update(layout, text) == 1);
  // Another width wraps without preparing anything, also next to a change.
  CHECK(Update(layout, text, 30.0F) == 0);
  CheckAsWhole(layout, text, 30.0F);
  text.insert(text.find("xhai"), "y ");
  CHECK(Update(layout, text, 60.0F) == 1);
  CheckAsWhole(layout, text, 60.0F);
  CHECK(Update(layout, text, 60.0F, {.size = 30}) == 4);
}

TEST_CASE("a long series of edits ends as a fresh layout would") {
  const std::vector<std::string> pieces = {
    "a",        " ",         "\n", "\n\n", "ti\u1EBFng", "e\u0302\u0301", "\u0628\u062A",
    "mmmmmmmm", "\U0001F600"};
  std::mt19937 random(12);  // NOLINT(bugprone-random-generator-seed): the same edits every run.
  std::string text;
  DocumentLayout layout = Layout(text, 120.0F);
  for (int step = 0; step < 300; ++step) {
    const size_t at = FloorCodePoint(text, random() % (text.size() + 1));
    if (random() % 3 == 0) {
      const size_t end = FloorCodePoint(text, at + (random() % 12));
      text.erase(at, end > at ? end - at : 0);
    } else {
      text.insert(at, pieces[random() % pieces.size()]);
    }
    Update(layout, text, 120.0F);
    const DocumentLayout fresh = Layout(text, 120.0F);
    REQUIRE(layout.line_count() == fresh.line_count());
    CHECK(layout.size() == fresh.size());
    for (size_t i = 0; i < layout.line_count(); ++i) {
      CHECK(layout.Line(i).begin == fresh.Line(i).begin);
      CHECK(layout.Line(i).end == fresh.Line(i).end);
      CHECK(layout.Line(i).top == fresh.Line(i).top);
    }
  }
  CheckAsWhole(layout, text, 120.0F);
}

TEST_CASE("an offset where a line wraps has two places, told apart by the affinity") {
  const std::string text = "Ti\u1EBFng Vi\u1EC7t c\u00F3 d\u1EA5u\nx";
  const float width = Width("Ti\u1EBFng Vi\u1EC7t");
  const DocumentLayout layout = Layout(text, width);
  REQUIRE(layout.line_count() == 3);
  const size_t wrap = layout.Line(1).begin;
  CHECK(layout.Line(0).end == wrap);
  CHECK(layout.Caret(wrap, Affinity::kDownstream).line == 1);
  CHECK(layout.Caret(wrap, Affinity::kDownstream).x == 0);
  CHECK(layout.Caret(wrap, Affinity::kUpstream).line == 0);
  CHECK(layout.Caret(wrap, Affinity::kUpstream).x >= width - 0.1F);
  // At a line break, and inside a line, it makes no difference.
  for (const size_t offset :
       {size_t{0}, size_t{2}, layout.Line(1).end, layout.Line(2).begin, text.size()}) {
    CHECK(layout.Caret(offset, Affinity::kUpstream).line ==
          layout.Caret(offset, Affinity::kDownstream).line);
  }
  CHECK(layout.Caret(layout.Line(1).end).line == 1);
  CHECK(layout.Caret(layout.Line(2).begin).line == 2);
  CHECK(layout.Caret(1000).line == 2);

  // Right of a wrapped line is its end.
  CHECK(layout.PositionOnLine(1000, 0) ==
        DocumentPosition{.offset = wrap, .affinity = Affinity::kUpstream});
  CHECK(layout.PositionOnLine(-5, 1) == DocumentPosition{.offset = wrap});
  CHECK(layout.PositionOnLine(1000, 1) == DocumentPosition{.offset = layout.Line(1).end});
}

TEST_CASE("a point finds the nearest line and offset") {
  const std::string text = "ab\n\nc\u00E0";
  const DocumentLayout layout = Layout(text);
  const float height = layout.Line(0).height;
  CHECK(layout.HitTest({.x = -10, .y = -100}).offset == 0);
  CHECK(layout.HitTest({.x = 1000, .y = 0}).offset == 2);
  CHECK(layout.HitTest({.x = 1000, .y = height * 1.5F}).offset == 3);
  CHECK(layout.HitTest({.x = 0, .y = height * 2.5F}).offset == 4);
  CHECK(layout.HitTest({.x = 1000, .y = 1000}).offset == text.size());
  CHECK(layout.LineAt(-1) == 0);
  CHECK(layout.LineAt(1000) == 2);
  // Up and down keep the x.
  const DocumentCaret caret = layout.Caret(1);
  CHECK(layout.PositionOnLine(caret.x, 2).offset == 5);
}

TEST_CASE("a selection shows its line breaks, also of empty lines") {
  const std::string text = "ab\n\ncd\nef";
  const DocumentLayout layout = Layout(text);
  const float height = layout.Line(0).height;
  const std::vector<Rect> all = layout.SelectionRects(0, text.size());
  REQUIRE(all.size() == 6);
  CHECK(all[0].width == doctest::Approx(Width("ab")));
  CHECK(all[1].x == doctest::Approx(Width("ab")));
  CHECK(all[1].width == doctest::Approx(height / 3));
  CHECK(all[2].x == 0);  // The empty line.
  CHECK(all[2].y == doctest::Approx(height));
  CHECK(all[2].width == doctest::Approx(height / 3));
  CHECK(all[5].width == doctest::Approx(Width("ef")));
  // Up to the start of a line: the break before it, nothing of the line.
  CHECK(layout.SelectionRects(2, 3).size() == 1);
  CHECK(layout.SelectionRects(3, 3).empty());
  CHECK(layout.SelectionRects(3, 4).size() == 1);
  // Only the lines that show.
  CHECK(layout.SelectionRects(0, text.size(), height * 1.2F, height * 1.8F).size() == 1);
  CHECK(layout.SelectionRects(0, text.size(), height * 100).empty());
}

TEST_CASE("right-to-left lines lie against the width, their break to the left") {
  const DocumentLayout layout = Layout("\u0628\u062A\nab", 200.0F);
  const std::vector<Rect> rects = layout.SelectionRects(0, 5);
  REQUIRE(rects.size() == 2);
  CHECK(rects[0].x + rects[0].width == doctest::Approx(200));
  CHECK(rects[1].x + rects[1].width == doctest::Approx(rects[0].x));
  CHECK(layout.Caret(0).x == doctest::Approx(200));
}

TEST_CASE("only the lines that may show give glyphs") {
  std::string text;
  for (int i = 0; i < 100; ++i) {
    text += "h\u00E0ng\n";
  }
  const DocumentLayout layout = Layout(text);
  const DocumentLine line = layout.Line(50);
  const std::vector<GlyphRun> runs =
    layout.GlyphRuns({.x = 0, .y = -line.top}, Color{}, 0, line.height);
  CHECK(!runs.empty());
  CHECK(runs.size() < 10);
  CHECK(layout.GlyphRuns({}, Color{}).size() == 100);
}

}  // namespace
}  // namespace mimikit
