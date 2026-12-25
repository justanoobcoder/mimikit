#include "text/font_provider.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>

#include <doctest/doctest.h>

#include "test_fonts.hpp"

namespace mimikit {
namespace {

std::shared_ptr<const FontFace> Match(const FontQuery& query) {
  auto face = TestFonts().Match(query);
  REQUIRE(face.has_value());
  return *face;
}

TEST_CASE("an empty family matches the default sans-serif, in the weight asked for") {
  const auto regular = Match({});
  CHECK(IsFile(regular, "DejaVuSans.ttf"));
  CHECK(regular->data().size() > 1000);
  CHECK(IsFile(Match({.weight = 700}), "DejaVuSans-Bold.ttf"));
}

TEST_CASE("repeated lookups give the same face") {
  CHECK(Match({})->id() == Match({})->id());
  // Another query that ends at the same file.
  CHECK(Match({.family = "DejaVu Sans"}) == Match({}));
  CHECK(Match({.family = "no such family"}) == Match({}));
}

TEST_CASE("the first installed family of a list is taken") {
  const auto inter = Match({.family = "Inter"});
  CHECK(Match({.family = "no such family, Inter, DejaVu Sans"}) == inter);
  CHECK(Match({.family = " Inter ,DejaVu Sans"}) == inter);
  CHECK(Match({.family = "DejaVu Sans, Inter"}) == Match({}));
  CHECK(Match({.family = "no such family, nor this"}) == Match({}));
  CHECK(Match({.family = " , ,"}) == Match({}));
  CHECK(IsFile(Match({.family = "no such family, Inter", .weight = 700}), "Inter.ttc"));
}

TEST_CASE("a face inside a collection keeps its index") {
  const auto face = Match({.family = "Inter", .weight = 700});
  CHECK(IsFile(face, "Inter.ttc"));
  CHECK(face->options().collection_index == 14);
  const auto italic = Match({.family = "Inter", .italic = true});
  CHECK(italic->options().collection_index == 3);
  CHECK(italic->data().data() == face->data().data());
}

TEST_CASE("a variable font gives its instances and the weights between them") {
  const auto bold = Match({.family = "Inter Variable", .weight = 700});
  CHECK(IsFile(bold, "InterVariable.ttf"));
  CHECK(bold->options().named_instance == 7);

  const auto between = Match({.family = "Inter Variable", .weight = 550});
  REQUIRE(IsFile(between, "InterVariable.ttf"));
  REQUIRE(!between->options().variations.empty());
  const FontVariation weight = between->options().variations.front();
  CHECK(weight.tag == 0x77676874);  // 'wght'
  CHECK(weight.value == doctest::Approx(550));
  CHECK(between != bold);
  CHECK(between->data().data() == bold->data().data());
}

TEST_CASE("fallback finds the font that has all the code points") {
  const auto emoji = TestFonts().Fallback({}, U"\U0001F468\U0001F469", true);
  CHECK(IsFile(emoji, "NotoColorEmoji.ttf"));
  CHECK(TestFonts().Fallback({}, U"\U0001F468\U0001F469", true) == emoji);
  // DejaVu has the umbrella too; which one wins depends on the presentation.
  CHECK(IsFile(TestFonts().Fallback({}, U"\u2614", true), "NotoColorEmoji.ttf"));
  CHECK(IsFile(TestFonts().Fallback({}, U"\u2614", false), "DejaVuSans.ttf"));
}

TEST_CASE("fallback returns null when no font has the code points") {
  CHECK(TestFonts().Fallback({}, U"\U000E000F", false) == nullptr);
  CHECK(TestFonts().Fallback({}, U"a\U000E000F", false) == nullptr);
}

// A provider that sees a bitmap font in a temporary directory, and with `test_fonts` also those.
// Only that font, family "Tiny", has U+F0000.
std::unique_ptr<FontconfigProvider> WithBitmapFont(bool test_fonts) {
  const auto directory = std::filesystem::temp_directory_path() / "mimikit-test-bitmap-font";
  std::filesystem::create_directories(directory);
  std::ofstream(directory / "tiny.bdf") << "STARTFONT 2.1\n"
                                           "FONT tiny\nSIZE 8 75 75\nFONTBOUNDINGBOX 8 8 0 0\n"
                                           "STARTPROPERTIES 3\nFAMILY_NAME \"Tiny\"\n"
                                           "FONT_ASCENT 8\nFONT_DESCENT 0\nENDPROPERTIES\n"
                                           "CHARS 1\nSTARTCHAR a\nENCODING 983040\n"
                                           "SWIDTH 500 0\nDWIDTH 8 0\nBBX 8 1 0 0\n"
                                           "BITMAP\nFF\nENDCHAR\nENDFONT\n";
  std::string xml = "<fontconfig><cachedir>" + (directory / "cache").string() + "</cachedir><dir>" +
                    directory.string() + "</dir>";
  if (test_fonts) {
    xml += "<dir>" + std::string(std::getenv("MIMIKIT_TEST_FONTS")) + "</dir>";
  }
  auto provider = FontconfigProvider::Create(xml + "</fontconfig>");
  REQUIRE(provider.has_value());
  return *std::move(provider);
}

TEST_CASE("a font that is not SFNT is never used, since HarfBuzz cannot read it") {
  const auto provider = WithBitmapFont(true);
  const auto face = provider->Match({.family = "Tiny"});
  REQUIRE(face.has_value());
  CHECK(!IsFile(*face, "tiny.bdf"));
  CHECK(provider->Fallback({}, U"\U000F0000", false) == nullptr);
  CHECK(!WithBitmapFont(false)->Match({}).has_value());
}

TEST_CASE("a broken configuration is an error") {
  CHECK(!FontconfigProvider::Create("<fontconfig>").has_value());
}

}  // namespace
}  // namespace mimikit
