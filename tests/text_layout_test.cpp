#include "text/text_layout.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <doctest/doctest.h>

#include "test_fonts.hpp"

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
  CHECK(prepared->min_width() == doctest::Approx(Width("Ti\u1EBFng")));

  CHECK(prepared->Wrap().lines().size() == 2);
  CHECK(prepared->Wrap(prepared->natural_width()).lines().size() == 2);
  // One word on each line.
  CHECK(prepared->Wrap(prepared->min_width()).lines().size() == 5);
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
  text += "x";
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

}  // namespace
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

}  // namespace mimikit
