#include "text/font_provider.hpp"

#include <doctest/doctest.h>

#include "test_fonts.hpp"

namespace mimikit {
namespace {

std::shared_ptr<const FontFace> Match(const FontQuery& query) {
  REQUIRE(TestFonts() != nullptr);
  auto face = TestFonts()->Match(query);
  REQUIRE(face.has_value());
  return *face;
}

bool IsFile(const std::shared_ptr<const FontFace>& face, std::string_view file) {
  return face && face->options().name.ends_with(file);
}

TEST_CASE("an empty family matches the default sans-serif, in the weight asked for") {
  const auto regular = Match({});
  CHECK(IsFile(regular, "/DejaVuSans.ttf"));
  CHECK(regular->data().size() > 1000);
  CHECK(IsFile(Match({.weight = 700}), "/DejaVuSans-Bold.ttf"));
}

TEST_CASE("repeated lookups give the same face") {
  CHECK(Match({})->id() == Match({})->id());
  // Another query that ends at the same file.
  CHECK(Match({.family = "DejaVu Sans"}) == Match({}));
  CHECK(Match({.family = "no such family"}) == Match({}));
}

TEST_CASE("a face inside a collection keeps its index") {
  const auto face = Match({.family = "Inter", .weight = 700});
  CHECK(IsFile(face, "/Inter.ttc"));
  CHECK(face->options().collection_index == 14);
  const auto italic = Match({.family = "Inter", .italic = true});
  CHECK(italic->options().collection_index == 3);
  CHECK(italic->data().data() == face->data().data());
}

TEST_CASE("a variable font gives its instances and the weights between them") {
  const auto bold = Match({.family = "Inter Variable", .weight = 700});
  CHECK(IsFile(bold, "/InterVariable.ttf"));
  CHECK(bold->options().named_instance == 7);

  const auto between = Match({.family = "Inter Variable", .weight = 550});
  REQUIRE(IsFile(between, "/InterVariable.ttf"));
  REQUIRE(!between->options().variations.empty());
  const FontVariation weight = between->options().variations.front();
  CHECK(weight.tag == 0x77676874);  // 'wght'
  CHECK(weight.value == doctest::Approx(550));
  CHECK(between != bold);
  CHECK(between->data().data() == bold->data().data());
}

TEST_CASE("fallback finds the font that has all the code points") {
  const auto emoji = TestFonts()->Fallback({}, U"\U0001F468\U0001F469", true);
  CHECK(IsFile(emoji, "/NotoColorEmoji.ttf"));
  CHECK(TestFonts()->Fallback({}, U"\U0001F468\U0001F469", true) == emoji);
  // DejaVu has the umbrella too; which one wins depends on the presentation.
  CHECK(IsFile(TestFonts()->Fallback({}, U"\u2614", true), "/NotoColorEmoji.ttf"));
  CHECK(IsFile(TestFonts()->Fallback({}, U"\u2614", false), "/DejaVuSans.ttf"));
}

TEST_CASE("fallback returns null when no font has the code points") {
  CHECK(TestFonts()->Fallback({}, U"\U000E000F", false) == nullptr);
  CHECK(TestFonts()->Fallback({}, U"a\U000E000F", false) == nullptr);
}

TEST_CASE("a broken configuration is an error") {
  CHECK(!FontconfigProvider::Create("<fontconfig>").has_value());
}

}  // namespace
}  // namespace mimikit
