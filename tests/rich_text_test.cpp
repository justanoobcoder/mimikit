#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

using Parts = std::vector<TextPart>;

constexpr Color kBlue{.blue = 1};

std::vector<Color> ColorsOf(const std::vector<GlyphRun>& runs) {
  std::vector<Color> colors(runs.size());
  std::ranges::transform(runs, colors.begin(), &GlyphRun::color);
  return colors;
}

TEST_CASE("the parts of a rich text have their own font, size and color") {
  TestWindow window(Column({}, RichText(Parts{{.text = "one "},
                                              {.text = "two", .size = 28, .weight = 700},
                                              {.text = " three", .color = kRed}},
                                        {.text = {.color = kBlue}})));
  const std::vector<GlyphRun> runs = Runs(window.Paint());
  REQUIRE(runs.size() == 3);
  CHECK(ColorsOf(runs) == std::vector{kBlue, kBlue, kRed});
  CHECK(runs[0].size == style::kTextSize);
  CHECK(runs[1].size == 28);
  CHECK(runs[1].font != runs[0].font);
  CHECK(runs[2].font == runs[0].font);
  CHECK(runs[0].origin.y == runs[1].origin.y);
  CHECK(window.host.errors.empty());
}

TEST_CASE("a color does not move the letters") {
  TestWindow plain(Column({}, Text("AVAVA")));
  TestWindow colored(Column({}, RichText(Parts{{.text = "AV"}, {.text = "AVA", .color = kRed}})));
  const std::vector<GlyphRun> whole = Runs(plain.Paint());
  const std::vector<GlyphRun> parts = Runs(colored.Paint());
  REQUIRE(whole.size() == 1);
  REQUIRE(parts.size() == 2);
  std::vector<Glyph> joined = parts[0].glyphs;
  joined.insert(joined.end(), parts[1].glyphs.begin(), parts[1].glyphs.end());
  CHECK(joined == whole[0].glyphs);
  CHECK(parts[1].origin == whole[0].origin);
}

TEST_CASE("a mark that starts a part stays with its letter") {
  TestWindow window(Column(
    {}, RichText(Parts{{.text = "Tie"}, {.text = "\u0302\u0301ng", .color = kRed, .underline = true}})));
  const std::vector<Rect> lines = Filled(window.Paint(), kRed);
  REQUIRE(lines.size() == 1);
  CHECK(lines[0].x == doctest::Approx(Width("Ti\u1EBF")).epsilon(0.05));
}

TEST_CASE("lines and backgrounds follow a part over its lines without the spaces at the end") {
  TestWindow window(Column({}, RichText(Parts{{.text = "aa "},
                                              {.text = "bb cc", .background = kBlue, .underline = true},
                                              {.text = " dd", .color = kRed, .strikethrough = true}})));
  // Wraps after "bb ".
  const Frame frame = window.Paint(Width("aa bb c"), 100);
  const std::vector<Rect> backgrounds = Filled(frame, kBlue);
  REQUIRE(backgrounds.size() == 2);
  CHECK(backgrounds[0].x == doctest::Approx(Width("aa bb") - Width("bb")).epsilon(0.05));
  CHECK(backgrounds[0].width == doctest::Approx(Width("bb")).epsilon(0.1));
  CHECK(backgrounds[1].x == 0);
  CHECK(backgrounds[1].y >= backgrounds[0].y + backgrounds[0].height);
  // The underline has the color of the letters, and the other line that of its part.
  const std::vector<Rect> under = Underlines(frame);
  REQUIRE(under.size() == 2);
  CHECK(under[0].height == 1);
  CHECK(under[0].x == backgrounds[0].x);
  const std::vector<Rect> across = Filled(frame, kRed);
  REQUIRE(across.size() == 1);
  CHECK(across[0].y < under[1].y);
}

TEST_CASE("a change of nothing but colors lays out nothing") {
  const Signal<Parts> parts(Parts{{.text = "one"}, {.text = " two", .color = kRed}});
  auto probe = std::make_unique<Probe>(RichText(parts));
  const Probe* watched = probe.get();
  TestWindow window(Element(std::move(probe)));
  window.Paint();
  const int arranges = watched->arranges();
  REQUIRE(arranges > 0);
  const int invalidations = window.host.invalidations;

  parts.set(Parts{{.text = "one"}, {.text = " two", .color = kBlue, .underline = true}});
  CHECK(window.host.invalidations > invalidations);
  CHECK(ColorsOf(Runs(window.Paint())).back() == kBlue);
  CHECK(watched->arranges() == arranges);

  parts.set(Parts{{.text = "one"}, {.text = " two", .size = 30}});
  CHECK(Runs(window.Paint()).back().size == 30);
  CHECK(watched->arranges() > arranges);
}

TEST_CASE("a selection goes over the parts and stays when only their looks change") {
  const Signal<Parts> parts(Parts{{.text = "a\tb"}, {.text = "\x01" "cd", .color = kRed}});
  TestWindow window(Column({}, RichText(parts, {.text = {.selectable = true}})));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, Width("a b") - Width("b"), LineHeight() / 2);
  Send(window, PointerAction::kMove, Width("a bc"), LineHeight() / 2);
  Release(window, Width("a bc"), LineHeight() / 2);
  // Without the control character, by which the offsets of the parts are shorter too.
  CHECK(window.host.primary == "bc");
  const std::vector<GlyphRun> runs = Runs(window.Paint());
  REQUIRE(runs.size() == 2);
  CHECK(runs[1].glyphs.size() == 2);

  parts.set(Parts{{.text = "a b"}, {.text = "cd", .weight = 700}});
  CHECK(Filled(window.Paint(), kLightTheme.selection).size() == 1);
  parts.set(Parts{{.text = "other"}});
  CHECK(Filled(window.Paint(), kLightTheme.selection).empty());
}

TEST_CASE("a rich text without letters is as high as a line") {
  for (const Parts& parts : {Parts{}, Parts{{.text = "", .size = 40}}}) {
    Probed probed(RichText(parts));
    TestWindow window(Column({}, std::move(probed.element)));
    CHECK(Runs(window.Paint()).empty());
    CHECK(probed.probe->bounds().height == doctest::Approx(LineHeight()));
  }
}

TEST_CASE("the ellipsis has the color of the letter before it") {
  TestWindow window(Column({}, RichText(Parts{{.text = "a "}, {.text = "long red text", .color = kRed}},
                                        {.text = {.max_lines = 1}})));
  const std::vector<GlyphRun> runs = Runs(window.Paint(Width("a long r"), 40));
  REQUIRE(runs.size() == 3);
  CHECK(ColorsOf(runs)[1] == kRed);
  CHECK(ColorsOf(runs)[2] == kRed);
}

}  // namespace
}  // namespace mimikit
