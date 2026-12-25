#include "text/text_layout.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "test_fonts.hpp"
#include "text/unicode.hpp"

namespace mimikit {
namespace {

TextLayout Layout(std::string_view text, std::optional<float> max_width = std::nullopt,
                  const TextStyle& style = {.size = 20}) {
  Shaper shaper(TestFonts());
  auto layout = TextLayout::Create(shaper, text, style, max_width);
  REQUIRE(layout.has_value());
  return *std::move(layout);
}

float Width(std::string_view text) { return Layout(text).size().width; }

std::vector<std::string> Lines(std::string_view text, std::optional<float> max_width) {
  const TextLayout layout = Layout(text, max_width);
  std::vector<std::string> lines;
  lines.reserve(layout.lines().size());
  for (const TextLine& line : layout.lines()) {
    lines.emplace_back(text.substr(line.begin, line.end - line.begin));
  }
  return lines;
}

using Strings = std::vector<std::string>;

TEST_CASE("Vietnamese wraps at spaces, which hang past the line") {
  const std::string text = "Ti\u1EBFng Vi\u1EC7t c\u00F3 d\u1EA5u";
  const float two_words = Width("Ti\u1EBFng Vi\u1EC7t");
  const Strings expected{"Ti\u1EBFng Vi\u1EC7t ", "c\u00F3 d\u1EA5u"};
  CHECK(Lines(text, two_words) == expected);
  CHECK(Layout(text, two_words).size().width == doctest::Approx(two_words));
  // Decomposed letters break at the same places.
  const Strings apart = Lines("Tie\u0302\u0301ng Vie\u0323\u0302t co\u0301", two_words);
  CHECK(apart == Strings{"Tie\u0302\u0301ng Vie\u0323\u0302t ", "co\u0301"});
  // Text laid out at its own width is not wrapped.
  CHECK(Lines(text, Width(text)) == Strings{text});
}

TEST_CASE("lines follow each other by their height") {
  const TextLayout layout = Layout("a\nb");
  REQUIRE(layout.lines().size() == 2);
  const TextLine& first = layout.lines()[0];
  const TextLine& second = layout.lines()[1];
  CHECK(first.baseline == doctest::Approx(first.ascent));
  CHECK(second.baseline == doctest::Approx(first.baseline + first.descent + second.ascent));
  CHECK(layout.size().height == doctest::Approx(second.baseline + second.descent));
}

TEST_CASE("every newline ends a line, and empty lines have the font's height") {
  CHECK(Lines("a\n\nb", std::nullopt) == Strings{"a", "", "b"});
  CHECK(Lines("a\r\nb\rc\u2028d\n", 500.0F) == Strings{"a", "b", "c", "d", ""});
  CHECK(Lines("\r\n", std::nullopt) == Strings{"", ""});
  const TextLayout empty = Layout("");
  REQUIRE(empty.lines().size() == 1);
  CHECK(empty.size().width == 0);
  CHECK(empty.size().height == doctest::Approx(Layout("a").size().height));
  CHECK(Layout("\n\n").size().height == doctest::Approx(3 * empty.size().height));
  CHECK(empty.GlyphRuns({}, Color{}).empty());
}

TEST_CASE("a word wider than the line breaks between grapheme clusters") {
  const Strings lines = Lines("mmmm", Width("mm"));
  CHECK(lines == Strings{"mm", "mm"});
  for (const float width : {0.0F, 1.0F}) {
    CHECK(Lines("ae\u0302\u0301 b", width) == Strings{"a", "e\u0302\u0301 ", "b"});
    CHECK(Lines("\U0001F468\u200D\U0001F469x", width) ==
          Strings{"\U0001F468\u200D\U0001F469", "x"});
  }
  CHECK(Lines("", 0.0F) == Strings{""});
}

TEST_CASE("a line never starts inside a grapheme cluster") {
  // The mark belongs to the space before it, so the space cannot hang on the first line.
  CHECK(Lines("mm \u0301x", Width("mm"))[0] == "mm");
}

TEST_CASE("wrapping stays exact far into a long paragraph") {
  const std::string text(60000, 'm');
  const TextLayout layout = Layout(text, Width("mmmmmmm"));
  size_t wrong = 0;
  for (const TextLine& line : layout.lines().first(layout.lines().size() - 1)) {
    wrong += line.end - line.begin != 7 ? 1 : 0;
  }
  CHECK(wrong == 0);
}

TEST_CASE("an emoji makes its line as high as its font") {
  const TextLayout layout = Layout("a \U0001F600\nb");
  REQUIRE(layout.lines().size() == 2);
  CHECK(layout.lines()[0].runs.size() == 2);
  // Noto reaches a little further below the baseline than DejaVu.
  CHECK(layout.lines()[0].descent > layout.lines()[1].descent);
}

TEST_CASE("a right-to-left paragraph is aligned to the right edge") {
  const TextLayout layout = Layout("\u0628\u062A \u0628\u062A\nab", 200.0F);
  REQUIRE(layout.lines().size() == 2);
  const TextLine& arabic = layout.lines()[0];
  CHECK(arabic.x == doctest::Approx(200 - arabic.width));
  CHECK(layout.lines()[1].x == 0);

  // The space at the end of the wrapped line hangs on the left.
  const TextLayout wrapped = Layout("\u0628\u062A \u0628\u062A", arabic.width - 1);
  REQUIRE(wrapped.lines().size() == 2);
  const TextLine& first = wrapped.lines()[0];
  CHECK(first.runs_x < first.x);
  CHECK(first.x + first.width == doctest::Approx(arabic.width - 1));
}

TEST_CASE("each line is shaped on its own and reordered on its own") {
  // Beh takes its initial or final form only next to a letter on the same line.
  const TextLayout cut = Layout("\u0628\u0628", 0.0F);
  REQUIRE(cut.lines().size() == 2);
  CHECK(cut.lines()[0].runs.front().glyphs.front().id ==
        Layout("\u0628").lines()[0].runs.front().glyphs.front().id);

  // The Arabic words swap within a line but not across lines.
  const std::string text = "ab \u0628 \u062A";
  const TextLayout wrapped = Layout(text, Width("ab \u0628"));
  REQUIRE(wrapped.lines().size() == 2);
  CHECK(wrapped.lines()[0].runs.back().glyphs.back().cluster == 5);
  CHECK(wrapped.lines()[1].begin == 6);
}

TEST_CASE("prepared text wraps to any width without being prepared again") {
  Shaper shaper(TestFonts());
  const std::string text = "Ti\u1EBFng Vi\u1EC7t c\u00F3 d\u1EA5u \nab";
  const auto prepared = PreparedText::Create(shaper, text, {.size = 20});
  REQUIRE(prepared.has_value());
  CHECK(prepared->natural_width() ==
        doctest::Approx(Width("Ti\u1EBFng Vi\u1EC7t c\u00F3 d\u1EA5u")));
  CHECK(prepared->MinWidth({}) == doctest::Approx(Width("Ti\u1EBFng")));

  CHECK(prepared->Wrap().lines().size() == 2);
  CHECK(prepared->Wrap(prepared->natural_width()).lines().size() == 2);
  // One word on each line.
  CHECK(prepared->Wrap(prepared->MinWidth({})).lines().size() == 5);
  const TextLayout wrapped = prepared->Wrap(prepared->natural_width());
  // The space before the newline hangs: it has its room, but not in the width.
  CHECK(wrapped.lines()[0].advance > wrapped.lines()[0].width);
  CHECK(wrapped.size().width == doctest::Approx(prepared->natural_width()));
}

TEST_CASE("long text without break opportunities, or full of them, wraps in linear time") {
  // Each of these took quadratic time once, which at this size runs into the test's timeout.
  CHECK(Layout(std::string(200000, 'm'), 300.0F).lines().size() > 1000);
  std::string spaces;
  std::string scripts;
  for (int i = 0; i < 100000; ++i) {
    spaces += " \t";
    if (i % 4 == 0) {
      scripts += "a\u0431 ";
    }
  }
  CHECK(Layout(spaces, 300.0F).lines().size() == 1);
  CHECK(Layout(scripts, 300.0F).lines().size() > 1000);
}

TEST_CASE("a long line fits its own width") {
  std::string text;
  for (int i = 0; i < 160; ++i) {
    text += "Hello world ";
  }
  text += 'x';
  for (const float size : {13.7F, 17.3F}) {
    CAPTURE(size);
    Shaper shaper(TestFonts());
    const auto prepared = PreparedText::Create(shaper, text, {.size = size});
    REQUIRE(prepared.has_value());
    CHECK(prepared->Wrap(prepared->natural_width()).lines().size() == 1);
    CHECK(prepared->Wrap(prepared->Wrap().size().width).lines().size() == 1);
  }
}

TEST_CASE("glyph runs carry the size and color and start at the origin") {
  const TextLayout layout = Layout("ab\ncd");
  const Color red{.red = 1};
  const std::vector<GlyphRun> runs = layout.GlyphRuns({.x = 10, .y = 30}, red);
  REQUIRE(runs.size() == 2);
  CHECK(runs[0].size == 20);
  CHECK(runs[0].color == red);
  CHECK(runs[0].origin == Point{.x = 10, .y = 30 + layout.lines()[0].baseline});
  CHECK(runs[1].origin.y == 30 + layout.lines()[1].baseline);
  REQUIRE(runs[0].glyphs.size() == 2);
  CHECK(runs[0].glyphs[0].position == Point{});
  CHECK(runs[0].glyphs[1].position.x ==
        doctest::Approx(layout.lines()[0].runs[0].glyphs[0].advance));
}

TEST_CASE("a combining mark keeps its offset from the pen") {
  // DejaVu has no precomposed q with a circumflex, so the mark is placed by its offset.
  const std::vector<GlyphRun> runs = Layout("q\u0302").GlyphRuns({}, Color{});
  REQUIRE(runs.size() == 1);
  REQUIRE(runs[0].glyphs.size() == 2);
  CHECK(runs[0].glyphs[1].position.x < Width("q"));
}

// Checks what a line in one direction must do: every caret offset has its own place, in the order
// of the text, and the whole text spans the line.
void CheckSingleDirection(const std::string& text, bool right_to_left) {
  CAPTURE(text);
  const TextLayout layout = Layout(text);
  const TextLine& line = layout.lines().front();
  const std::vector<size_t> boundaries = GraphemeBoundaries(text);
  float previous = 0;
  for (const size_t offset : boundaries) {
    CAPTURE(offset);
    const float x = layout.CaretX(offset);
    CHECK(layout.OffsetAt(x) == offset);
    if (offset > 0) {
      CHECK((right_to_left ? x < previous : x > previous));
    }
    previous = x;
  }
  for (size_t offset = 0; offset <= text.size(); ++offset) {
    const auto next = std::ranges::upper_bound(boundaries, offset);
    CHECK(layout.CaretX(offset) == layout.CaretX(*std::prev(next)));
  }
  const std::vector<TextSpan> spans = layout.SelectionSpans(0, text.size());
  REQUIRE(spans.size() == 1);
  CHECK(spans[0].left == doctest::Approx(line.runs_x));
  CHECK(spans[0].right == doctest::Approx(line.runs_x + line.advance));
}

TEST_CASE("every grapheme boundary of text in one direction has its own caret position") {
  for (const char* text :
       {"Hello, world", "  two  spaces  ", "a\tb", "Tie\u0302\u0301ng Vie\u0323\u0302t",
        "e\u0323\u0302", "q\u0302q", "office fi ffl", "AV To",
        "a\U0001F468\u200D\U0001F469\u200D\U0001F467b \U0001F600"}) {
    CheckSingleDirection(text, false);
  }
  for (const char* text : {"\u05E9\u05DC\u05D5\u05DD \u05E2\u05D5\u05DC\u05DD ",
                           "\u0628\u062A \u0644\u0627 \u0628\u064E"}) {
    CheckSingleDirection(text, true);
  }
}

TEST_CASE("a ligature is split evenly among its letters") {
  const TextLayout layout = Layout("ffi");
  const TextLine& line = layout.lines().front();
  REQUIRE(line.runs.size() == 1);
  REQUIRE(line.runs[0].glyphs.size() == 1);
  for (size_t i = 0; i <= 3; ++i) {
    CHECK(layout.CaretX(i) == doctest::Approx(line.advance * static_cast<float>(i) / 3));
  }
  // Lam and alef make one glyph too, which the lam has the right half of.
  const TextLayout arabic = Layout("\u0644\u0627");
  const float width = arabic.lines().front().advance;
  REQUIRE(arabic.lines().front().runs.front().glyphs.size() == 1);
  CHECK(arabic.CaretX(0) == doctest::Approx(width));
  CHECK(arabic.CaretX(2) == doctest::Approx(width / 2));
  CHECK(arabic.CaretX(4) == doctest::Approx(0));
}

TEST_CASE("the middle of a letter decides where a point goes") {
  const TextLayout layout = Layout("mm");
  const float one = Width("m");
  CHECK(layout.OffsetAt(-10) == 0);
  CHECK(layout.OffsetAt(one * 0.4F) == 0);
  CHECK(layout.OffsetAt(one * 0.6F) == 1);
  CHECK(layout.OffsetAt(one * 1.6F) == 2);
  CHECK(layout.OffsetAt(1000) == 2);

  const TextLayout hebrew = Layout("\u05DD\u05DD");
  const float letter = Width("\u05DD");
  CHECK(hebrew.OffsetAt(-10) == 4);
  CHECK(hebrew.OffsetAt(letter * 0.4F) == 4);
  CHECK(hebrew.OffsetAt(letter * 0.6F) == 2);
  CHECK(hebrew.OffsetAt(letter * 1.6F) == 0);
  CHECK(hebrew.OffsetAt(1000) == 0);
}

TEST_CASE("either half of a letter gives that letter") {
  const TextLayout latin = Layout("mm");
  const float one = Width("m");
  CHECK(latin.ClusterAt(-10) == 0);
  CHECK(latin.ClusterAt(one * 0.9F) == 0);
  CHECK(latin.ClusterAt(one * 1.1F) == 1);
  CHECK(latin.ClusterAt(1000) == 1);

  // The letters of a ligature have equal parts of it, from the right in Arabic.
  const TextLayout ligature = Layout("ffi");
  const float third = ligature.lines().front().advance / 3;
  CHECK(ligature.ClusterAt(third * 0.9F) == 0);
  CHECK(ligature.ClusterAt(third * 1.9F) == 1);
  CHECK(ligature.ClusterAt(third * 2.9F) == 2);
  const TextLayout arabic = Layout("\u0644\u0627");
  const float half = arabic.lines().front().advance / 2;
  CHECK(arabic.ClusterAt(half * 0.1F) == 2);
  CHECK(arabic.ClusterAt(half * 1.9F) == 0);
  CHECK(arabic.ClusterAt(-10) == 2);
  CHECK(arabic.ClusterAt(1000) == 0);

  CHECK(Layout("").ClusterAt(5) == 0);
}

TEST_CASE("between two directions the caret is at the letter after it") {
  const std::string text = "ab\u05D0\u05D1cd";
  const TextLayout layout = Layout(text);
  const float ab = Width("ab");
  const float hebrew = Width("\u05D0\u05D1");
  CHECK(layout.CaretX(2) == doctest::Approx(ab + hebrew));  // The right edge of alef.
  CHECK(layout.CaretX(6) == doctest::Approx(ab + hebrew));  // The left edge of c.
  CHECK(layout.CaretX(text.size()) == doctest::Approx(layout.lines().front().advance));
  // At the end of the text, where the last letter ends.
  CHECK(Layout("ab\u05D0\u05D1").CaretX(6) == doctest::Approx(ab));

  // From b to alef: two stretches with bet between them.
  const std::vector<TextSpan> spans = layout.SelectionSpans(1, 4);
  REQUIRE(spans.size() == 2);
  CHECK(spans[0].left == doctest::Approx(Width("a")));
  CHECK(spans[0].right == doctest::Approx(ab));
  CHECK(spans[1].left == doctest::Approx(ab + Width("\u05D1")));
  CHECK(spans[1].right == doctest::Approx(ab + hebrew));
  CHECK(layout.SelectionSpans(0, text.size()).size() == 1);
  CHECK(layout.SelectionSpans(3, 3).empty());
}

TEST_CASE("a grapheme cluster in two runs is one letter") {
  // U+0D4E joins what follows it, here a letter of the other direction.
  const std::string text = "a\u0D4E\u05D0b";
  const TextLayout layout = Layout(text);
  REQUIRE(layout.lines().front().runs.size() == 4);
  CHECK(layout.CaretX(4) == layout.CaretX(1));
  CHECK(layout.CaretX(6) > layout.CaretX(1));
  const std::vector<TextSpan> spans = layout.SelectionSpans(1, 6);
  REQUIRE(spans.size() == 1);
  CHECK(spans[0].left == doctest::Approx(layout.CaretX(1)));
  CHECK(spans[0].right == doctest::Approx(layout.CaretX(6)));
}

TEST_CASE("carets follow the lines of a layout") {
  const TextLayout empty = Layout("");
  CHECK(empty.CaretX(0) == 0);
  CHECK(empty.OffsetAt(50) == 0);
  CHECK(empty.SelectionSpans(0, 0).empty());
  CHECK(Layout("", 200.0F).CaretX(0) == 0);

  const TextLayout layout = Layout("ab\r\ncd");
  CHECK(layout.CaretX(2) == doctest::Approx(Width("ab")));
  CHECK(layout.CaretX(4) == 0);
  CHECK(layout.CaretX(5) == doctest::Approx(Width("c")));
  CHECK(layout.OffsetAt(1000, 1) == 6);
  CHECK(layout.SelectionSpans(0, 5, 1) ==
        std::vector<TextSpan>{{.left = 0, .right = layout.CaretX(5)}});

  // Right-to-left text that is aligned to a width.
  const TextLayout aligned = Layout("\u05D0\u05D1", 200.0F);
  CHECK(aligned.CaretX(0) == doctest::Approx(200));
  CHECK(aligned.CaretX(4) == doctest::Approx(aligned.lines().front().x));
}

TextLayout Cut(std::string_view text, std::optional<float> max_width, int max_lines = 1,
               const TextStyle& style = {.size = 20}) {
  Shaper shaper(TestFonts());
  const auto prepared = PreparedText::Create(shaper, text, style);
  REQUIRE(prepared.has_value());
  return prepared->Wrap(max_width, {.max_lines = max_lines});
}

// The run of the ellipsis, which shows no bytes of the text.
bool IsEllipsis(const ShapedRun& run, const TextLine& line) {
  return run.begin == line.end && run.end == line.end;
}

bool IsCut(const TextLayout& layout) {
  const TextLine& line = layout.lines().back();
  return std::ranges::any_of(line.runs,
                             [&line](const ShapedRun& run) { return IsEllipsis(run, line); });
}

std::string_view Shown(std::string_view text, const TextLine& line) {
  return text.substr(line.begin, line.end - line.begin);
}

TEST_CASE("text past its last line ends it with an ellipsis, without the spaces before it") {
  const std::string_view text = "Hello world again";
  const TextLayout word = Cut(text, Width("Hello wo\u2026"));
  REQUIRE(word.lines().size() == 1);
  CHECK(Shown(text, word.lines()[0]) == "Hello wo");
  CHECK(IsCut(word));
  CHECK(word.size().width == doctest::Approx(Width("Hello wo\u2026")));
  CHECK(IsEllipsis(word.lines()[0].runs.back(), word.lines()[0]));

  CHECK(Shown(text, Cut(text, Width("Hello \u2026")).lines()[0]) == "Hello");

  const TextLayout two = Cut(text, Width("Hello w"), 2);
  REQUIRE(two.lines().size() == 2);
  CHECK(Shown(text, two.lines()[0]) == "Hello ");
  CHECK(Shown(text, two.lines()[1]).starts_with("wor"));
  CHECK(IsCut(two));

  CHECK_FALSE(IsCut(Cut(text, Width(text))));
  CHECK_FALSE(IsCut(Cut(text, std::nullopt)));
  CHECK_FALSE(IsCut(Cut(text, Width("Hello w"), 3)));
  CHECK(Cut(text, Width("Hello w"), 0).lines().size() == 3);
}

TEST_CASE("what a newline puts past the last line is shown by an ellipsis") {
  const TextLayout one = Cut("ab\ncd", std::nullopt);
  REQUIRE(one.lines().size() == 1);
  CHECK(one.lines()[0].end == 2);
  CHECK(IsCut(one));
  CHECK(one.size().width == doctest::Approx(Width("ab\u2026")));
  CHECK_FALSE(IsCut(Cut("ab\ncd", std::nullopt, 2)));
  CHECK(IsCut(Cut("a\n", std::nullopt)));

  const TextLayout empty = Cut("a\n\nb", 200.0F, 2);
  REQUIRE(empty.lines().size() == 2);
  CHECK(empty.lines()[1].width == doctest::Approx(Width("\u2026")));
  CHECK(IsCut(empty));
}

TEST_CASE("a width without room for a letter leaves the ellipsis alone") {
  Shaper shaper(TestFonts());
  const auto prepared = PreparedText::Create(shaper, "mmmm mm", {.size = 20});
  REQUIRE(prepared.has_value());
  CHECK(prepared->EllipsisWidth() == doctest::Approx(Width("\u2026")));
  for (const float width : {0.0F, prepared->EllipsisWidth()}) {
    const TextLayout layout = prepared->Wrap(width, {.max_lines = 1});
    REQUIRE(layout.lines().size() == 1);
    CHECK(layout.lines()[0].end == 0);
    REQUIRE(layout.lines()[0].runs.size() == 1);
    CHECK(layout.size().width == doctest::Approx(prepared->EllipsisWidth()));
    CHECK(layout.size().height > 0);
    CHECK(layout.CaretX(5) == 0);
    CHECK(layout.OffsetAt(100) == 0);
    CHECK(layout.SelectionSpans(0, 7).empty());
  }
}

TEST_CASE("the ellipsis is at the logical end of the line") {
  // Right to left: at the left.
  const std::string_view hebrew = "\u05D0\u05D1\u05D2 \u05D3\u05D4\u05D5 \u05D6\u05D7\u05D8";
  const TextLayout rtl = Cut(hebrew, 100.0F);
  REQUIRE(IsCut(rtl));
  CHECK(IsEllipsis(rtl.lines()[0].runs.front(), rtl.lines()[0]));
  CHECK(rtl.lines()[0].x == doctest::Approx(100 - rtl.lines()[0].width));
  CHECK(rtl.lines()[0].runs_x == doctest::Approx(rtl.lines()[0].x));

  // A left-to-right paragraph that is cut within its right-to-left part: still at the right.
  const std::string_view mixed = "ab \u05D0\u05D1\u05D2\u05D3\u05D4\u05D5 cd";
  const TextLayout right = Cut(mixed, Width("ab \u05D0\u05D1\u05D2\u2026"));
  REQUIRE(IsCut(right));
  CHECK(IsEllipsis(right.lines()[0].runs.back(), right.lines()[0]));
  // And the other way round.
  const TextLayout left = Cut("\u05D0\u05D1 abcdef", Width("\u05D0\u05D1 abc\u2026"));
  REQUIRE(IsCut(left));
  CHECK(IsEllipsis(left.lines()[0].runs.front(), left.lines()[0]));
}

TEST_CASE("a primary font without an ellipsis takes it from another one") {
  const TextStyle style{.font = {.family = "Noto Color Emoji"}, .size = 20};
  const TextLayout layout = Cut("abcdefgh", 60.0F, 1, style);
  REQUIRE(IsCut(layout));
  const ShapedRun& ellipsis = layout.lines()[0].runs.back();
  CHECK_FALSE(IsFile(ellipsis.font, "NotoColorEmoji.ttf"));
  REQUIRE(ellipsis.glyphs.size() == 1);
  CHECK(ellipsis.glyphs[0].id != 0);
}

TEST_CASE("a cut line fits every width and is cut between grapheme clusters") {
  const std::string_view texts[] = {
    "Hello wide  world",
    "Tie\u0302\u0301ng Vie\u0323\u0302t co\u0301 da\u0302\u0301u",
    "a\U0001F468\u200D\U0001F469\u200D\U0001F467b \U0001F1FB\U0001F1F3\U0001F44D\U0001F3FDz",
    "\u0628\u0628\u0628 \u0628\u062A\u0628 \u0644\u0627\u0644\u0627",
    "ab \u05D0\u05D1\u05D2 12 cd \u0628\u0628",
    "\u05D0\u05D1 abc 123 \u05D2",
    "office fi ffl\nnext",
  };
  for (const std::string_view text : texts) {
    CAPTURE(text);
    Shaper shaper(TestFonts());
    const auto prepared = PreparedText::Create(shaper, text, {.size = 20});
    REQUIRE(prepared.has_value());
    const std::vector<size_t> boundaries = GraphemeBoundaries(text);
    for (const int max_lines : {1, 2}) {
      const int widest = static_cast<int>(std::ceil(prepared->natural_width())) + 30;
      for (int pixels = 0; pixels < widest; ++pixels) {
        const auto width = static_cast<float>(pixels);
        CAPTURE(width);
        CAPTURE(max_lines);
        const TextLayout layout = prepared->Wrap(width, {.max_lines = max_lines});
        REQUIRE(layout.lines().size() <= static_cast<size_t>(max_lines));
        const TextLine& last = layout.lines().back();
        CHECK(std::ranges::binary_search(boundaries, last.end));
        if (!IsCut(layout)) {
          continue;
        }
        if (width >= prepared->EllipsisWidth()) {
          CHECK(last.width <= width + (1.0F / 32));
        }
        CHECK_FALSE(Shown(text, last).ends_with(' '));
        for (size_t offset = 0; offset <= text.size(); ++offset) {
          const float x = layout.CaretX(offset);
          // Spaces hang past the end of the lines before the cut one, and an ellipsis alone may be
          // wider than the layout. In a right-to-left paragraph that is past the left edge.
          const float past =
            std::max({width, prepared->EllipsisWidth(), layout.lines()[0].advance});
          CHECK(x >= width - past - 1);
          CHECK(x <= past + 1);
          CHECK(layout.OffsetAt(x, layout.lines().size() - 1) <= last.end);
        }
      }
    }
  }
}

// Lays out a text of several styles.
TextLayout LayoutStyled(std::string_view text, std::vector<TextStyleRun> styles,
                        std::optional<float> max_width = std::nullopt, int max_lines = 0) {
  Shaper shaper(TestFonts());
  const auto prepared = PreparedText::Create(shaper, text, std::move(styles));
  REQUIRE(prepared.has_value());
  return prepared->Wrap(max_width, {.max_lines = max_lines});
}

TEST_CASE("each style has its own font and size, on one baseline") {
  const TextStyle bold{.font = {.weight = 700}, .size = 40};
  const TextLayout layout =
    LayoutStyled("ab cd ef", {{.style = {.size = 20}}, {3, bold}, {5, {.size = 20}}});
  REQUIRE(layout.lines().size() == 1);
  const TextLine& line = layout.lines()[0];
  REQUIRE(line.runs.size() == 3);
  CHECK(line.runs[1].size == 40);
  CHECK(line.runs[1].font != line.runs[0].font);
  CHECK(line.runs[1].begin == 3);
  CHECK(line.runs[1].end == 5);
  CHECK(line.runs[2].font == line.runs[0].font);
  // The line is as high as its largest letters, and each part as wide as on its own.
  CHECK(line.ascent == doctest::Approx(Layout("cd", std::nullopt, bold).lines()[0].ascent));
  CHECK(layout.CaretX(3) == doctest::Approx(Layout("ab ").lines()[0].advance));
  CHECK(layout.CaretX(5) - layout.CaretX(3) ==
        doctest::Approx(Layout("cd", std::nullopt, bold).size().width));
}

TEST_CASE("a line is only as high as the styles on it") {
  const TextLayout layout = LayoutStyled("a\nb\n\nc", {{.style = {.size = 20}}, {2, {.size = 40}}});
  REQUIRE(layout.lines().size() == 4);
  CHECK(layout.lines()[0].ascent == doctest::Approx(layout.lines()[1].ascent / 2));
  // An empty line has the style of its place.
  CHECK(layout.lines()[2].ascent == doctest::Approx(layout.lines()[1].ascent));
}

TEST_CASE("a style that begins inside a grapheme cluster leaves the marks on their letter") {
  // The second style begins between "e" and its two marks.
  const std::string text = "Tie\u0302\u0301ng";
  const TextLayout layout =
    LayoutStyled(text, {{.style = {.size = 20}}, {3, {.font = {.weight = 700}, .size = 20}}});
  REQUIRE(layout.lines().size() == 1);
  const TextLine& line = layout.lines()[0];
  REQUIRE(line.runs.size() == 2);
  CHECK(line.runs[0].end == 7);
  CHECK(line.runs[1].begin == 7);
  CHECK(layout.CaretX(7) == doctest::Approx(Width("Ti\u1EBF")));
}

TEST_CASE("equal styles do not cut a run") {
  const TextLayout layout =
    LayoutStyled("\u0628\u0628", {{.style = {.size = 20}}, {2, {.size = 20}}});
  REQUIRE(layout.lines()[0].runs.size() == 1);
  CHECK(layout.lines()[0].advance == doctest::Approx(Layout("\u0628\u0628").lines()[0].advance));
}

TEST_CASE("the direction and the line breaks are those of the whole paragraph") {
  // The Latin word is large, and the paragraph still runs from right to left.
  const std::string text = "\u0628\u0628 abc \u0628\u0628";
  const TextLayout mixed =
    LayoutStyled(text, {{.style = {.size = 20}}, {5, {.size = 30}}, {8, {.size = 20}}}, 500.0F);
  CHECK(mixed.lines()[0].right_to_left);
  CHECK(mixed.CaretX(0) > mixed.CaretX(9));
  // A style that changes within a word gives no place to break it.
  const TextLayout word =
    LayoutStyled("mm mmmm", {{.style = {.size = 20}}, {5, {.font = {.weight = 700}, .size = 20}}},
                 Width("mm mmm"));
  REQUIRE(word.lines().size() == 2);
  CHECK(word.lines()[1].begin == 3);
}

TEST_CASE("the ellipsis has the style of the letter before it and fits") {
  const std::vector<TextStyleRun> styles{{.style = {.size = 20}}, {4, {.size = 40}}};
  for (const float width : {60.0F, 100.0F, 150.0F, 200.0F}) {
    const TextLayout layout = LayoutStyled("mmm mmmmmmmmmm", styles, width, 1);
    REQUIRE(layout.lines().size() == 1);
    const TextLine& line = layout.lines()[0];
    REQUIRE(line.runs.size() >= 2);
    CHECK(line.runs.back().size == line.runs[line.runs.size() - 2].size);
    CHECK(line.width <= width + 0.1F);
  }
}

TEST_CASE("only the lines near the visible range have glyph runs") {
  std::string text;
  for (int line = 0; line < 100; ++line) {
    text += "a\n";
  }
  const TextLayout layout = Layout(text);
  const float top = 300;
  const float bottom = 400;
  // As far as the renderer looks for ink outside of a clip.
  const float overhang = 3 * 20.0F;
  std::vector<float> expected;
  for (const GlyphRun& run : layout.GlyphRuns({.y = -200}, Color{})) {
    if (run.origin.y > top - overhang && run.origin.y < bottom + overhang) {
      expected.push_back(run.origin.y);
    }
  }
  std::vector<float> drawn;
  for (const GlyphRun& run : layout.GlyphRuns({.y = -200}, Color{}, top, bottom)) {
    drawn.push_back(run.origin.y);
  }
  CHECK(drawn == expected);
  CHECK(drawn.size() < 20);
  CHECK_FALSE(drawn.empty());
  CHECK(layout.GlyphRuns({}, Color{}, -500, -400).empty());
}

// The text in the style of Layout, laid out with `options`.
TextLayout LayoutWith(std::string_view text, std::optional<float> max_width,
                      const LineOptions& options) {
  Shaper shaper(TestFonts());
  const auto prepared = PreparedText::Create(shaper, text, {.size = 20});
  REQUIRE(prepared.has_value());
  return prepared->Wrap(max_width, options);
}

TEST_CASE("lines are as high as they are told to be, with the letters in the middle") {
  const TextLayout plain = Layout("a\n\nb");
  for (const LineHeight height : {LineHeight::Times(2), LineHeight::Pixels(40)}) {
    const TextLayout high = LayoutWith("a\n\nb", std::nullopt, {.height = height});
    REQUIRE(high.lines().size() == 3);
    CHECK(high.size().height == doctest::Approx(120));
    CHECK(high.next_top() == doctest::Approx(120));
    for (size_t i = 0; i < 3; ++i) {
      const TextLine& line = high.lines()[i];
      const TextLine& as_is = plain.lines()[i];
      CHECK(line.ascent + line.descent == doctest::Approx(40));
      CHECK(line.baseline - line.ascent == doctest::Approx(40.0F * static_cast<float>(i)));
      CHECK(line.ascent - as_is.ascent == doctest::Approx(line.descent - as_is.descent));
    }
  }
  // Lower than the letters: the lines overlap, and still go down.
  const TextLayout low = LayoutWith("a\nb", std::nullopt, {.height = LineHeight::Pixels(5)});
  CHECK(low.size().height == doctest::Approx(10));
  CHECK(low.lines()[1].baseline - low.lines()[0].baseline == doctest::Approx(5));
  CHECK(LayoutWith("a\nb", std::nullopt, {.height = LineHeight::Pixels(-5)}).size().height == 0);
  const LineHeight unknown = LineHeight::Times(std::numeric_limits<float>::quiet_NaN());
  CHECK(LayoutWith("a", std::nullopt, {.height = unknown}).size().height == 0);
}

TEST_CASE("a factor for the height is of the largest letters on the line") {
  Shaper shaper(TestFonts());
  const auto prepared = PreparedText::Create(shaper, "ab\nc",
                                             {{.style = {.size = 10}},
                                              {.begin = 1, .style = {.size = 30}},
                                              {.begin = 2, .style = {.size = 10}}});
  REQUIRE(prepared.has_value());
  const TextLayout layout =
    prepared->Wrap(std::nullopt, {.height = LineHeight{.factor = 1.5F, .pixels = 1}});
  CHECK(layout.lines()[0].ascent + layout.lines()[0].descent == doctest::Approx(46));
  CHECK(layout.lines()[1].ascent + layout.lines()[1].descent == doctest::Approx(16));
}

// The lines of `text`, with a newline after each, laid out with `options`.
std::string Broken(std::string_view text, float max_width, const LineOptions& options) {
  std::string lines;
  const TextLayout layout = LayoutWith(text, max_width, options);
  for (const TextLine& line : layout.lines()) {
    lines.append(text.substr(line.begin, line.end - line.begin)).append("\n");
  }
  return lines;
}

TEST_CASE("a word that must not break runs over the edge") {
  const float narrow = Width("mm");
  CHECK(Broken("a mmmm b", narrow, {.wrap = TextWrap::kWords}) == "a \nmmmm \nb\n");
  CHECK(Broken("mmmm", 0, {.wrap = TextWrap::kWords}) == "mmmm\n");
  const TextLayout layout = LayoutWith("a mmmm b", narrow, {.wrap = TextWrap::kWords});
  CHECK(layout.size().width == doctest::Approx(Width("mmmm")));
  // It starts at the edge, however the lines are aligned.
  const TextLayout centered =
    LayoutWith("a mmmm b", narrow, {.before = 0.5F, .wrap = TextWrap::kWords});
  CHECK(centered.lines()[1].x == 0);
}

TEST_CASE("text that does not wrap has the lines that its newlines make") {
  CHECK(Broken("a b c\n\nd e", 1, {.wrap = TextWrap::kNone}) == "a b c\n\nd e\n");
  CHECK(LayoutWith("a b c", 1, {.wrap = TextWrap::kNone}).size().width ==
        doctest::Approx(Width("a b c")));
}

TEST_CASE("with a limit of lines, each line that is too wide ends with an ellipsis") {
  const float width = Width("mm") + Width("\u2026");
  const auto cut = [&](TextWrap wrap) {
    return Broken("mmmm a\nm\nmmmmm\nmm", width, {.max_lines = 3, .wrap = wrap});
  };
  CHECK(cut(TextWrap::kNone) == "mm\nm\nmm\n");
  CHECK(cut(TextWrap::kWords) == "mm\na\nm\n");
  const TextLayout layout =
    LayoutWith("mmmm a\nm", width, {.max_lines = 5, .wrap = TextWrap::kNone});
  CHECK(layout.size().width <= width + 0.1F);
}

TEST_CASE("the narrowest width is that of the longest word or line, or of an ellipsis") {
  Shaper shaper(TestFonts());
  const auto prepared = PreparedText::Create(shaper, "a bcd\nef", {.size = 20});
  REQUIRE(prepared.has_value());
  CHECK(prepared->MinWidth({}) == doctest::Approx(Width("bcd")));
  CHECK(prepared->MinWidth({.wrap = TextWrap::kWords}) == doctest::Approx(Width("bcd")));
  CHECK(prepared->MinWidth({.wrap = TextWrap::kNone}) == doctest::Approx(Width("a bcd")));
  CHECK(prepared->MinWidth({.max_lines = 1, .wrap = TextWrap::kNone}) ==
        doctest::Approx(Width("\u2026")));
}

TEST_CASE("the app may say which way all paragraphs read") {
  Shaper shaper(TestFonts());
  const auto layout = [&shaper](std::string_view text, TextDirection direction) {
    const auto prepared = PreparedText::Create(shaper, text, {{.style = {.size = 20}}}, direction);
    REQUIRE(prepared.has_value());
    return prepared->Wrap(200);
  };
  const TextLayout turned = layout("abc!\n\n12", TextDirection::kRightToLeft);
  for (const TextLine& line : turned.lines()) {
    CHECK(line.right_to_left);
    CHECK(line.x + line.width == doctest::Approx(200));
  }
  // The mark ends the sentence, so it is at its left.
  CHECK(turned.lines()[0].runs.front().begin == 3);
  const TextLayout arabic = layout("\u0633\u0644!", TextDirection::kLeftToRight);
  CHECK_FALSE(arabic.lines()[0].right_to_left);
  CHECK(arabic.lines()[0].x == 0);
  CHECK(arabic.lines()[0].runs.back().begin == 4);
  CHECK_FALSE(layout("", TextDirection::kAuto).lines()[0].right_to_left);
}

TEST_CASE("only the first line of the text is indented") {
  const float word = Width("mm");
  const float width = Width("mm mm");
  const LineOptions indented{.indent = word / 2};
  CHECK(Broken("mm mm mm\nmm mm", width, indented) == "mm \nmm mm\nmm mm\n");
  const TextLayout layout = LayoutWith("mm mm mm\nmm mm", width, indented);
  CHECK(layout.lines()[0].x == doctest::Approx(word / 2));
  CHECK(layout.lines()[1].x == 0);
  CHECK(layout.lines()[2].x == 0);
  // It counts for the width, in which the text still fits.
  const TextLayout one = LayoutWith("mm", std::nullopt, indented);
  CHECK(one.size().width == doctest::Approx(1.5F * word));
  CHECK(Broken("mm mm", LayoutWith("mm mm", std::nullopt, indented).size().width, indented) ==
        "mm mm\n");
  // Out of the text, where it makes room for more.
  const LineOptions hanging{.indent = -word};
  CHECK(Broken("mm mm mm mm", width, hanging) == "mm mm \nmm mm\n");
  CHECK(LayoutWith("mm mm", width, hanging).lines()[0].x == doctest::Approx(-word));
}

TEST_CASE("the indent is at the side where a line starts, and before an alignment") {
  const TextLayout arabic = LayoutWith("\u0633\u0644\u0627\u0645", 200, {.indent = 30});
  CHECK(arabic.lines()[0].x + arabic.lines()[0].width == doctest::Approx(170));
  const TextLayout centered = LayoutWith("mm", 200, {.before = 0.5F, .indent = 30});
  CHECK(centered.lines()[0].x == doctest::Approx(30 + ((170 - Width("mm")) / 2)));
}

TEST_CASE("a line that is indented is cut in the width that is left") {
  const float width = 100;
  for (const TextWrap wrap : {TextWrap::kAnywhere, TextWrap::kNone}) {
    const TextLayout layout =
      LayoutWith("mmmm mmmm mmmm", width, {.max_lines = 1, .wrap = wrap, .indent = 40});
    REQUIRE(layout.lines().size() == 1);
    CHECK(layout.size().width <= width + 0.1F);
    CHECK(layout.lines()[0].end < 14);
  }
}

TEST_CASE("the narrowest width has room for the indent") {
  Shaper shaper(TestFonts());
  const auto prepared = PreparedText::Create(shaper, "a bcd\nef", {.size = 20});
  REQUIRE(prepared.has_value());
  CHECK(prepared->MinWidth({.indent = 5}) == doctest::Approx(Width("bcd")));
  CHECK(prepared->MinWidth({.indent = 90}) == doctest::Approx(90 + Width("a")));
  CHECK(prepared->MinWidth({.wrap = TextWrap::kNone, .indent = 5}) ==
        doctest::Approx(5 + Width("a bcd")));
  CHECK(prepared->MinWidth({.max_lines = 1, .indent = 5}) == doctest::Approx(5 + Width("\u2026")));
}

TEST_CASE("lines are aligned in the width, and the spaces that end them do not count") {
  Shaper shaper(TestFonts());
  const auto prepared = PreparedText::Create(shaper, "ab  \n\u0628\u0628", {.size = 20});
  REQUIRE(prepared.has_value());
  const auto x = [&prepared](float before, size_t line) {
    return prepared->Wrap(200, {.before = before}).lines()[line].x;
  };
  const TextLayout start = prepared->Wrap(200);
  const float free = 200 - start.lines()[0].width;
  const float free_arabic = 200 - start.lines()[1].width;
  CHECK(x(0, 0) == 0);
  CHECK(x(0.5F, 0) == doctest::Approx(free / 2));
  CHECK(x(1, 0) == doctest::Approx(free));
  CHECK(x(0, 1) == doctest::Approx(free_arabic));
  CHECK(x(0.5F, 1) == doctest::Approx(free_arabic / 2));
  CHECK(x(1, 1) == 0);

  const TextLayout centered = prepared->Wrap(200, {.before = 0.5F});
  CHECK(centered.CaretX(0) == doctest::Approx(free / 2));
  CHECK(centered.OffsetAt((free / 2) - 5) == 0);
  CHECK(centered.size().width == start.size().width);
  // Without room, or without a width, a line starts where it always does.
  CHECK(prepared->Wrap(1, {.max_lines = 1, .before = 0.5F}).lines()[0].x == 0);
  CHECK(prepared->Wrap(std::nullopt, {.before = 0.5F}).lines()[0].x == 0);
}

}  // namespace
}  // namespace mimikit
