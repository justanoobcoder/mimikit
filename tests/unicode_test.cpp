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

TEST_CASE("Code point boundaries are found, also in bytes that are no text") {
  CHECK(FloorCodePoint("aưb", 2) == 1);
  CHECK(FloorCodePoint("aưb", 3) == 3);
  CHECK(FloorCodePoint("aưb", 9) == 4);
  CHECK(FloorCodePoint("\x80\x80\x80", 2) == 0);
}

}  // namespace
}  // namespace mimikit
