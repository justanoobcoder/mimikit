#include "platform/linux/atspi_text.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

#include <doctest/doctest.h>

#include "core/text_input.hpp"

namespace mimikit {
namespace {

std::string Piece(std::string_view text, size_t offset, AtspiGranularity granularity) {
  const TextRange range = PieceAt(text, offset, granularity);
  REQUIRE(range.begin <= range.end);
  REQUIRE(range.end <= text.size());
  return std::string(text.substr(range.begin, range.end - range.begin));
}

TEST_CASE("characters are code points") {
  // Precomposed, then with a combining mark, then an emoji of four bytes.
  constexpr std::string_view kText = "ấa\u0323😀b";
  CHECK(CountCharacters(kText) == 5);
  CHECK(OffsetOfCharacter(kText, 0) == 0);
  CHECK(OffsetOfCharacter(kText, 1) == 3);
  CHECK(OffsetOfCharacter(kText, 2) == 4);
  CHECK(OffsetOfCharacter(kText, 3) == 6);
  CHECK(OffsetOfCharacter(kText, 4) == 10);
  CHECK(OffsetOfCharacter(kText, 5) == 11);
  for (const int32_t none :
       {-1, 6, std::numeric_limits<int32_t>::max(), std::numeric_limits<int32_t>::min()}) {
    CHECK(OffsetOfCharacter(kText, none) == std::nullopt);
  }
  CHECK(CountCharacters("") == 0);
  CHECK(OffsetOfCharacter("", 0) == 0);
  CHECK(OffsetOfCharacter("", 1) == std::nullopt);
}

TEST_CASE("text that D-Bus refuses is made valid, with as many characters") {
  std::string text("a\0b\uFFFEđ", 8);
  const size_t count = CountCharacters(text);
  MakeValid(text);
  CHECK(text == "a\uFFFDb\uFFFDđ");
  CHECK(CountCharacters(text) == count);
}

TEST_CASE("a character is a grapheme cluster") {
  constexpr auto kKind = AtspiGranularity::kCharacter;
  constexpr std::string_view kText = "xa\u0323👨‍👩‍👧\ny";
  CHECK(Piece(kText, 0, kKind) == "x");
  CHECK(Piece(kText, 1, kKind) == "a\u0323");
  CHECK(Piece(kText, 2, kKind) == "a\u0323");
  CHECK(Piece(kText, 8, kKind) == "👨‍👩‍👧");
  CHECK(Piece(kText, kText.size() - 2, kKind) == "\n");
  CHECK(Piece(kText, kText.size() - 1, kKind) == "y");
  CHECK(Piece(kText, kText.size(), kKind).empty());
  CHECK(Piece("", 0, kKind).empty());
}

TEST_CASE("a word goes up to the next one") {
  constexpr auto kKind = AtspiGranularity::kWord;
  constexpr std::string_view kText = "  Tiếng Việt, đó!\nHết";
  CHECK(Piece(kText, 0, kKind) == "  ");
  CHECK(Piece(kText, 5, kKind) == "Tiếng ");
  CHECK(Piece(kText, kText.find(','), kKind) == "Việt, ");
  CHECK(Piece(kText, kText.find('\n'), kKind) == "đó!\n");
  CHECK(Piece(kText, kText.size(), kKind) == "Hết");
  CHECK(Piece("a\n", 2, kKind).empty());
}

TEST_CASE("a word is found in a line of a mebibyte") {
  std::string text;
  while (text.size() < size_t{1} << 20) {
    text += "chữ ";
  }
  const size_t middle = text.find("chữ", text.size() / 2);
  CHECK(PieceAt(text, middle + 1, AtspiGranularity::kWord) ==
        TextRange{.begin = middle, .end = middle + 6});
  // One without any space is cut, but at a code point.
  const std::string letters(size_t{1} << 20, 'a');
  CHECK(PieceAt(letters, 500'000, AtspiGranularity::kCharacter) ==
        TextRange{.begin = 500'000, .end = 500'001});
  CHECK(Piece(letters, 500'000, AtspiGranularity::kWord).size() >= 4096);
}

TEST_CASE("sentences and paragraphs") {
  constexpr std::string_view kText = "Xin chào. Bạn (3.5 tuổi?) khoẻ?!  Tốt\nHết.\n";
  constexpr auto kSentence = AtspiGranularity::kSentence;
  CHECK(Piece(kText, 0, kSentence) == "Xin chào. ");
  CHECK(Piece(kText, kText.find("3.5"), kSentence) == "Bạn (3.5 tuổi?) ");
  CHECK(Piece(kText, kText.find("kho"), kSentence) == "khoẻ?!  ");
  CHECK(Piece(kText, kText.find("Tốt"), kSentence) == "Tốt\n");
  CHECK(Piece(kText, kText.find("Hết"), kSentence) == "Hết.\n");
  CHECK(Piece(kText, kText.size(), kSentence).empty());
  constexpr auto kParagraph = AtspiGranularity::kParagraph;
  CHECK(Piece(kText, kText.find('\n'), kParagraph).ends_with("Tốt\n"));
  CHECK(Piece(kText, kText.find("Hết"), kParagraph) == "Hết.\n");
  CHECK(Piece(kText, kText.size(), kParagraph).empty());
}

}  // namespace
}  // namespace mimikit
