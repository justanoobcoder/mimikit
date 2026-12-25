#include "text/shaper.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>
#include <hb-subset.h>

#include "test_fonts.hpp"

namespace mimikit {
namespace {

constexpr float kSize = 20;

// Shapes all of `text` as one line.
std::vector<ShapedRun> Shape(Shaper& shaper, std::string_view text, const FontQuery& query = {}) {
  const TextStyleRun style{.style = {.font = query, .size = kSize}};
  const auto itemized = shaper.Itemize(DecodeUtf8(text), {&style, 1});
  REQUIRE(itemized.has_value());
  return shaper.ShapeLine(*itemized, 0, itemized->text.code_points.size());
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
  const TextStyleRun style;
  const auto text = shaper.Itemize(DecodeUtf8("(a \u0431 (c) \u0434)"), {&style, 1});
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

TEST_CASE("runs name the bytes they show") {
  const auto runs = Shape("a \U0001F600 b");
  REQUIRE(runs.size() == 3);
  CHECK(runs[0].end == 2);
  CHECK(runs[1].begin == 2);
  CHECK(runs[1].end == 6);
  CHECK(runs[2].end == 8);
}

TEST_CASE("unmatched brackets past the bidi algorithm's limit do no harm") {
  const std::string text = std::string(100000, '(') + std::string(100000, ']');
  CHECK(Shape(text).size() == 1);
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

// DejaVu Sans with Latin and the precomposed letters of Vietnamese, but no combining marks.
std::shared_ptr<const FontFace> FaceWithoutMarks() {
  const std::shared_ptr<const FontFace> whole = LoadTestFont("DejaVuSans.ttf");
  const std::span<const std::byte> data = whole->data();
  hb_blob_t* blob =
    hb_blob_create(reinterpret_cast<const char*>(data.data()), static_cast<unsigned>(data.size()),
                   HB_MEMORY_MODE_READONLY, nullptr, nullptr);
  hb_face_t* face = hb_face_create(blob, 0);
  hb_subset_input_t* input = hb_subset_input_create_or_fail();
  hb_set_t* kept = hb_subset_input_unicode_set(input);
  hb_set_add_range(kept, 0x20, 0x7E);
  hb_set_add_range(kept, 0xC0, 0x1B0);
  hb_set_add_range(kept, 0x1EA0, 0x1EF9);
  hb_face_t* subset = hb_subset_or_fail(face, input);
  REQUIRE(subset != nullptr);
  hb_blob_t* made = hb_face_reference_blob(subset);
  unsigned length = 0;
  const char* bytes = hb_blob_get_data(made, &length);
  auto copy = std::make_unique<std::vector<char>>(bytes, bytes + length);
  hb_blob_destroy(made);
  hb_face_destroy(subset);
  hb_subset_input_destroy(input);
  hb_face_destroy(face);
  hb_blob_destroy(blob);
  const auto view = std::as_bytes(std::span(*copy));
  return FontFace::Create(view, [copy = std::move(copy)] {}, {.name = "without marks"});
}

// Matches the font without marks, and falls back to the test fonts, which have them.
class NoMarksProvider : public FontProvider {
 public:
  std::expected<std::shared_ptr<const FontFace>, Error> Match(const FontQuery& /*query*/) override {
    return face;
  }
  std::shared_ptr<const FontFace> Fallback(const FontQuery& query, std::u32string_view code_points,
                                           bool emoji) override {
    return TestFonts().Fallback(query, code_points, emoji);
  }

  std::shared_ptr<const FontFace> face = FaceWithoutMarks();
};

TEST_CASE("marks in any order stay in the font that has the composed letter") {
  NoMarksProvider provider;
  Shaper shaper(provider);
  struct Spelling {
    const char* marked;
    const char* composed;
  };
  const Spelling spellings[] = {
    // A mark below after the one above, which is not the canonical order.
    {"\u00EA\u0323", "\u1EC7"},
    {"e\u0302\u0323", "\u1EC7"},
    {"e\u0323\u0302", "\u1EC7"},
    {"\u0103\u0323", "\u1EB7"},
    {"a\u0306\u0323", "\u1EB7"},
    {"\u00CA\u0323", "\u1EC6"},
    {"E\u0302\u0323", "\u1EC6"},
    // The horn and each tone, the horn also after the tone.
    {"o\u031B\u0300", "\u1EDD"},
    {"o\u0300\u031B", "\u1EDD"},
    {"\u00F3\u031B", "\u1EDB"},
    {"\u01A1\u0309", "\u1EDF"},
    {"\u01A1\u0303", "\u1EE1"},
    {"\u1ECD\u031B", "\u1EE3"},
    {"u\u031B\u0300", "\u1EEB"},
    {"\u00FA\u031B", "\u1EE9"},
    {"\u01B0\u0309", "\u1EED"},
    {"\u01B0\u0303", "\u1EEF"},
    {"\u01B0\u0323", "\u1EF1"},
    {"O\u031B\u0301", "\u1EDA"},
    {"U\u0323\u031B", "\u1EF0"},
  };
  for (const auto& [marked, composed] : spellings) {
    CAPTURE(std::string(marked));
    // Between other letters, so that the clusters show the offsets.
    const std::string text = std::string("ti") + marked + "n";
    const auto runs = Shape(shaper, text);
    const auto expected = Shape(shaper, std::string("ti") + composed + "n");
    REQUIRE(runs.size() == 1);
    REQUIRE(expected.size() == 1);
    CHECK(runs[0].font == provider.face);
    CHECK(Ids(runs[0]) == Ids(expected[0]));
    CHECK(Clusters(runs[0]) == std::vector<size_t>{0, 1, 2, text.size() - 1});
  }
}

TEST_CASE("marks that no letter takes come from a font that has them") {
  NoMarksProvider provider;
  Shaper shaper(provider);
  const auto runs = Shape(shaper, "q\u0323");
  REQUIRE(runs.size() == 1);
  CHECK(runs[0].font != provider.face);
  CHECK(std::ranges::count(runs[0].glyphs, 0U, &ShapedGlyph::id) == 0);
}

}  // namespace
}  // namespace mimikit
