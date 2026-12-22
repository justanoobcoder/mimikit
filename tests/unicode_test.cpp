#include "text/unicode.hpp"

#include <cstddef>
#include <string>
#include <vector>

#include <doctest/doctest.h>

namespace mimikit {
namespace {

using Offsets = std::vector<size_t>;

TEST_CASE("Grapheme boundaries keep together what a reader sees as one letter") {
  CHECK(GraphemeBoundaries("") == Offsets{0});
  CHECK(GraphemeBoundaries("chào") == Offsets{0, 1, 2, 4, 5});
  // e + dot below + circumflex: one letter in three code points.
  CHECK(GraphemeBoundaries("e\u0323\u0302a") == Offsets{0, 5, 6});
  const std::string family = "👨\u200D👩\u200D👧";
  CHECK(GraphemeBoundaries(family + "!") == Offsets{0, family.size(), family.size() + 1});
  CHECK(GraphemeBoundaries("🇻🇳🇫🇷") == Offsets{0, 8, 16});
}

TEST_CASE("Grapheme boundaries cover invalid bytes") {
  CHECK(GraphemeBoundaries("a\xFF"
                           "b") == Offsets{0, 1, 2, 3});
}

TEST_CASE("Word segments tell words from what is between them") {
  CHECK(WordSegments("").empty());
  CHECK(WordSegments("xin chào, 42") ==
        std::vector<WordSegment>{{.begin = 0, .end = 3, .is_word = true},
                                 {.begin = 3, .end = 4},
                                 {.begin = 4, .end = 9, .is_word = true},
                                 {.begin = 9, .end = 10},
                                 {.begin = 10, .end = 11},
                                 {.begin = 11, .end = 13, .is_word = true}});
  // A decomposed letter does not split its word.
  CHECK(WordSegments("tie\u0302\u0301ng").size() == 1);
}

TEST_CASE("Folding for a search ignores case and the diacritics of Latin letters") {
  CHECK(FoldForSearch("Đà Nẵng") == U"da nang");
  CHECK(FoldForSearch("đá") == U"da");
  CHECK(FoldForSearch("Ánh Ưu Ở") == U"anh uu o");
  // The same, decomposed.
  CHECK(FoldForSearch("\u0110a\u0300 Na\u0306\u0303ng") == U"da nang");
  CHECK(FoldForSearch("A\u0301nh U\u031Bu O\u031B\u0309") == U"anh uu o");
  CHECK(FoldForSearch("") == U"");
}

TEST_CASE("Folding for a search keeps the marks of other scripts") {
  // Thai and Devanagari vowel signs.
  CHECK(FoldForSearch("กี") == U"กี");
  CHECK(FoldForSearch("कु") == U"कु");
  // Precomposed and decomposed Cyrillic and Hangul come out alike.
  CHECK(FoldForSearch("Й") == FoldForSearch("и\u0306"));
  CHECK(FoldForSearch("Й") == U"и\u0306");
  CHECK(FoldForSearch("한") == FoldForSearch("\u1112\u1161\u11AB"));
}

TEST_CASE("Folding for a search makes Latin, Greek and Cyrillic capitals small") {
  CHECK(FoldForSearch("ÆØŁŒ") == U"æøłœ");
  // Greek accents stay.
  CHECK(FoldForSearch("ΑΘΗΝΑ Οδός") == U"αθηνα οδο\u0301σ");
  CHECK(FoldForSearch("МОСКВА Є") == U"москва є");
}

TEST_CASE("A folded start is found as in the whole folded text") {
  CHECK(StartsWithFolded("Đà Nẵng", U"da n"));
  CHECK(StartsWithFolded("A\u0301nh", U"an"));
  CHECK(StartsWithFolded("Й", U"и"));
  CHECK(StartsWithFolded("", U""));
  CHECK_FALSE(StartsWithFolded("Đà", U"dan"));
  CHECK_FALSE(StartsWithFolded("Huế", U"a"));
}

TEST_CASE("Code point boundaries are found, also in bytes that are no text") {
  CHECK(FloorCodePoint("aưb", 2) == 1);
  CHECK(FloorCodePoint("aưb", 3) == 3);
  CHECK(FloorCodePoint("aưb", 9) == 4);
  CHECK(FloorCodePoint("\x80\x80\x80", 2) == 0);
}

}  // namespace
}  // namespace mimikit
