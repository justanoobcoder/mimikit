#include "text/shaper.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include <doctest/doctest.h>

#include "test_fonts.hpp"

namespace mimikit {
namespace {

constexpr float kSize = 20;

std::vector<ShapedRun> Shape(Shaper& shaper, std::string_view text, const FontQuery& query = {}) {
  auto runs = shaper.Shape(text, query, kSize);
  REQUIRE(runs.has_value());
  return *std::move(runs);
}

std::vector<ShapedRun> Shape(std::string_view text) {
  Shaper shaper(TestFonts());
  return Shape(shaper, text);
}

float Advance(const std::vector<ShapedRun>& runs) {
  float advance = 0;
  for (const ShapedRun& run : runs) {
    advance += run.advance;
  }
  return advance;
}

std::vector<uint32_t> Ids(const ShapedRun& run) {
  std::vector<uint32_t> ids(run.glyphs.size());
  std::ranges::transform(run.glyphs, ids.begin(), &ShapedGlyph::id);
  return ids;
}

std::vector<size_t> Clusters(const ShapedRun& run) {
  std::vector<size_t> clusters(run.glyphs.size());
  std::ranges::transform(run.glyphs, clusters.begin(), &ShapedGlyph::cluster);
  return clusters;
}

TEST_CASE("precomposed and decomposed Vietnamese letters shape alike") {
  const auto precomposed = Shape("\u1EBF");
  const auto decomposed = Shape("e\u0302\u0301");
  REQUIRE(precomposed.size() == 1);
  REQUIRE(decomposed.size() == 1);
  CHECK(Advance(precomposed) == doctest::Approx(Advance(decomposed)));
  CHECK(precomposed[0].advance > 5);
  CHECK(precomposed[0].metrics.ascent > precomposed[0].metrics.descent);
  for (const size_t cluster : Clusters(decomposed[0])) {
    CHECK(cluster == 0);
  }

  const auto words = Shape("Ti\u1EBFng Vi\u1EC7t");
  const auto apart = Shape("Tie\u0302\u0301ng Vie\u0323\u0302t");
  REQUIRE(words.size() == 1);
  REQUIRE(apart.size() == 1);
  CHECK(Advance(words) == doctest::Approx(Advance(apart)));
  // Byte offsets: the letter is three bytes precomposed and five decomposed.
  CHECK(Clusters(words[0]) == std::vector<size_t>{0, 1, 2, 5, 6, 7, 8, 9, 10, 13});
  CHECK(Clusters(apart[0]) == std::vector<size_t>{0, 1, 2, 7, 8, 9, 10, 11, 12, 17});
}

TEST_CASE("Arabic is joined and runs from right to left") {
  // Beh twice: the initial and final forms differ from the isolated one.
  const auto alone = Shape("\u0628");
  const auto joined = Shape("\u0628\u0628");
  REQUIRE(joined.size() == 1);
  REQUIRE(joined[0].glyphs.size() == 2);
  CHECK(joined[0].right_to_left);
  CHECK(joined[0].glyphs[0].id != joined[0].glyphs[1].id);
  CHECK(joined[0].glyphs[0].id != alone[0].glyphs[0].id);
  CHECK(Clusters(joined[0]) == std::vector<size_t>{2, 0});
}

TEST_CASE("mixed directions are reordered by run") {
  const auto ltr = Shape("ab \u0628\u062A cd");
  // The space after the Arabic word has its script but not its direction, so it is a run too.
  REQUIRE(ltr.size() == 4);
  CHECK(!ltr[0].right_to_left);
  CHECK(ltr[1].right_to_left);
  CHECK(Clusters(ltr[1]) == std::vector<size_t>{5, 3});
  CHECK(ltr[3].glyphs.back().cluster == 9);

  // A right-to-left paragraph: the first word is the rightmost, and a trailing space the leftmost.
  const auto rtl = Shape("\u0628 ab ");
  REQUIRE(rtl.size() == 3);
  CHECK(Clusters(rtl[0]) == std::vector<size_t>{5});
  CHECK(Clusters(rtl[1]) == std::vector<size_t>{3, 4});
  CHECK(Clusters(rtl[2]) == std::vector<size_t>{2, 0});
}

TEST_CASE("an emoji sequence is one glyph of the emoji font") {
  for (const char* text : {"\U0001F468\u200D\U0001F469\u200D\U0001F467", "\U0001F44D\U0001F3FD",
                           "\U0001F1FB\U0001F1F3", "1\uFE0F\u20E3"}) {
    CAPTURE(text);
    const auto runs = Shape(text);
    REQUIRE(runs.size() == 1);
    CHECK(IsFile(runs[0].font, "NotoColorEmoji.ttf"));
    CHECK(runs[0].glyphs.size() == 1);
    CHECK(runs[0].advance > 0);
  }
}

TEST_CASE("presentation chooses between the text and the emoji font") {
  CHECK(IsFile(Shape("\u2614")[0].font, "NotoColorEmoji.ttf"));
  CHECK(IsFile(Shape("\u2614\uFE0E")[0].font, "DejaVuSans.ttf"));
  CHECK(IsFile(Shape("\u263A")[0].font, "DejaVuSans.ttf"));
  CHECK(IsFile(Shape("\u263A\uFE0F")[0].font, "NotoColorEmoji.ttf"));
  const auto digits = Shape("0123 #*");
  REQUIRE(digits.size() == 1);
  CHECK(IsFile(digits[0].font, "DejaVuSans.ttf"));
}

TEST_CASE("text in several fonts is split between them") {
  const auto runs = Shape("a \U0001F600 b");
  REQUIRE(runs.size() == 3);
  CHECK(IsFile(runs[1].font, "NotoColorEmoji.ttf"));
  CHECK(Clusters(runs[1]) == std::vector<size_t>{2});
  CHECK(Clusters(runs[2]) == std::vector<size_t>{6, 7});
}

TEST_CASE("a character no font has is the primary font's missing glyph") {
  const auto runs = Shape("\U0010FFF0");
  REQUIRE(runs.size() == 1);
  CHECK(IsFile(runs[0].font, "DejaVuSans.ttf"));
  CHECK(Ids(runs[0]) == std::vector<uint32_t>{0});
}

TEST_CASE("brackets take the script of the text around them") {
  Shaper shaper(TestFonts());
  const auto text = shaper.Itemize(DecodeUtf8("(a \u0431 (c) \u0434)"), {});
  REQUIRE(text.has_value());
  // Latin "(a ", Cyrillic, Latin "c" in its brackets after it, Cyrillic up to the last bracket.
  CHECK(text->items.front().begin == 0);
  CHECK(text->items.back().begin == 10);
  CHECK(text->items.back().script == text->items.front().script);
}

TEST_CASE("invalid UTF-8 is replaced and offsets still fit the original") {
  const DecodedText decoded = DecodeUtf8(
    "a\xFF\xE1\xBA"
    "b\xC0\x80\xED\xA0\x80\xF4");
  CHECK(decoded.code_points == U"a\uFFFD\uFFFDb\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD");
  CHECK(decoded.offsets == std::vector<size_t>{0, 1, 2, 4, 5, 6, 7, 8, 9, 10, 11});
  const auto runs = Shape(
    "a\xFF"
    "b\xE1\xBA");
  REQUIRE(runs.size() == 1);
  CHECK(Clusters(runs[0]) == std::vector<size_t>{0, 1, 2, 3});
}

TEST_CASE("empty text has no runs") { CHECK(Shape("").empty()); }

TEST_CASE("a tab is as wide as a space") {
  CHECK(Advance(Shape("\t")) == doctest::Approx(Advance(Shape(" "))));
}

TEST_CASE("the variable font is shaped at its weight") {
  Shaper shaper(TestFonts());
  const auto width = [&shaper](int weight) {
    return Advance(Shape(shaper, "minimum", {.family = "Inter Variable", .weight = weight}));
  };
  CHECK(width(400) < width(550));
  CHECK(width(550) < width(700));
}

TEST_CASE("shaped items are cached and the least recently used is dropped") {
  Shaper shaper(TestFonts(), 2);
  const auto first = Shape(shaper, "one");
  CHECK(shaper.cache_misses() == 1);
  CHECK(Shape(shaper, "one")[0].glyphs == first[0].glyphs);
  CHECK(shaper.cache_hits() == 1);
  Shape(shaper, "two");
  Shape(shaper, "one");
  Shape(shaper, "three");  // Drops "two".
  CHECK(shaper.cache_misses() == 3);
  Shape(shaper, "one");
  CHECK(shaper.cache_misses() == 3);
  Shape(shaper, "two");
  CHECK(shaper.cache_misses() == 4);
  REQUIRE(shaper.Shape("one", {}, kSize * 2).has_value());
  CHECK(shaper.cache_misses() == 5);
}

TEST_CASE("a control character takes no room and draws no box") {
  for (const char* text : {"a\x01"
                           "b",
                           "a\x7F"
                           "b",
                           "a\u009F"
                           "b"}) {
    CAPTURE(text);
    const auto runs = Shape(text);
    CHECK(Advance(runs) == doctest::Approx(Advance(Shape("ab"))));
    for (const ShapedRun& run : runs) {
      CHECK(std::ranges::count(run.glyphs, 0U, &ShapedGlyph::id) == 0);
    }
  }
}

// The test fonts, remembering what the shaper asked a fallback for.
class RecordingProvider : public FontProvider {
 public:
  std::expected<std::shared_ptr<const FontFace>, Error> Match(const FontQuery& query) override {
    return TestFonts().Match(query);
  }
  std::shared_ptr<const FontFace> Fallback(const FontQuery& query, std::u32string_view code_points,
                                           bool emoji) override {
    asked.emplace_back(code_points);
    return TestFonts().Fallback(query, code_points, emoji);
  }

  std::vector<std::u32string> asked;
};

TEST_CASE("a format character that shows is looked for in other fonts") {
  RecordingProvider provider;
  Shaper shaper(provider);
  // Kaithi number sign: a format character, but not one that fonts may leave out.
  Shape(shaper, "\U000110BD");
  CHECK(provider.asked == std::vector<std::u32string>{U"\U000110BD"});
  // Zero width joiner, soft hyphen and a variation selector need no glyph.
  provider.asked.clear();
  Shape(shaper, "a\u200D\u00AD\uFE00");
  CHECK(provider.asked.empty());
}

}  // namespace
}  // namespace mimikit
