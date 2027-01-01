// Compares whole pictures of text with the ones in tests/golden, on Mesa's CPU renderers and with
// fixed fonts. See "Golden images" in docs/development.md for how to update them.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "core/window_frame.hpp"
#include "renderer/renderer.hpp"
#include "scene/frame.hpp"
#include "test_fonts.hpp"
#include "test_renderer.hpp"
#include "text/shaper.hpp"
#include "text/text_layout.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// How far a channel may be off: blending is rounded differently by other CPUs.
constexpr int kTolerance = 2;

constexpr Size kSize{.width = 240, .height = 88};
constexpr Size kToggles{.width = 344, .height = 168};
constexpr Size kRanges{.width = 200, .height = 136};
constexpr Size kCard{.width = 260, .height = 120};
constexpr Size kDrag{.width = 220, .height = 144};
constexpr Size kSwipe{.width = 320, .height = 64};
constexpr Size kSidePanel{.width = 260, .height = 120};
constexpr Size kTips{.width = 336, .height = 104};
constexpr Size kAreas{.width = 240, .height = 168};
constexpr Size kRich{.width = 220, .height = 104};
constexpr Size kTitled{.width = 220, .height = 72};

// Draws `text` in black on white, wrapped to the frame.
Snapshot DrawText(const TestRenderer& renderer, std::string_view text, float scale) {
  Frame frame{.pixel_size = {static_cast<uint32_t>(std::lround(kSize.width * scale)),
                             static_cast<uint32_t>(std::lround(kSize.height * scale))},
              .scale = scale,
              .background = {1, 1, 1, 1}};
  Shaper shaper(TestFonts());
  constexpr float kMargin = 8;
  const auto layout = TextLayout::Create(shaper, text, {.size = 16}, kSize.width - (2 * kMargin));
  REQUIRE(layout.has_value());
  CHECK(layout->size().height <= kSize.height - (2 * kMargin));
  for (GlyphRun& run : layout->GlyphRuns({kMargin, kMargin}, Color{})) {
    frame.items.emplace_back(std::move(run));
  }
  return renderer.Draw(frame);
}

// Encodes an opaque image as a binary PPM, which needs no library.
std::string ToPpm(const Snapshot& image) {
  std::string ppm =
    "P6\n" + std::to_string(image.size.width) + " " + std::to_string(image.size.height) + "\n255\n";
  for (std::size_t i = 0; i < image.rgba.size(); i += 4) {
    ppm.append(image.rgba.begin() + static_cast<std::ptrdiff_t>(i),
               image.rgba.begin() + static_cast<std::ptrdiff_t>(i) + 3);
  }
  return ppm;
}

// Returns how many bytes differ by more than the tolerance; all of them if the sizes do.
std::size_t CountDifferences(std::string_view actual, std::string_view expected) {
  if (actual.size() != expected.size()) {
    return actual.size();
  }
  std::size_t differences = 0;
  for (std::size_t i = 0; i < actual.size(); ++i) {
    const int difference =
      static_cast<unsigned char>(actual[i]) - static_cast<unsigned char>(expected[i]);
    differences += std::abs(difference) > kTolerance ? 1 : 0;
  }
  return differences;
}

void CheckGolden(const Snapshot& image, const std::string& name) {
  const char* directory = std::getenv("MIMIKIT_GOLDEN_DIR");
  REQUIRE(directory != nullptr);
  const std::filesystem::path golden = std::filesystem::path(directory) / (name + ".ppm");
  const std::string actual = ToPpm(image);
  if (std::getenv("MIMIKIT_UPDATE_GOLDEN") != nullptr) {
    std::ofstream(golden, std::ios::binary) << actual;
    return;
  }
  std::ifstream stream(golden, std::ios::binary);
  const std::string expected{std::istreambuf_iterator<char>(stream), {}};
  const std::size_t differences = CountDifferences(actual, expected);
  if (differences != 0) {
    const auto output = std::filesystem::temp_directory_path() /
                        ((TestsOpenGl() ? "mimikit-opengl-" : "mimikit-") + name + ".ppm");
    std::ofstream(output, std::ios::binary) << actual;
    FAIL_CHECK(name << ": " << differences << " bytes differ, see " << output.string());
  }
}

struct GoldenText {
  std::string name;
  std::string_view text;
};

TEST_CASE("text matches the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  const std::vector<GoldenText> texts = {
    {"vietnamese", "Tiếng Việt có dấu: ằ ẵ ặ ễ ộ ử ỹ Đ. Chữ dài thì tự xuống dòng."},
    {"emoji", "Hello 👋🏽 family 👨‍👩‍👧 1 ❤️ 2 ❤︎ end"},
    {"arabic", "Arabic: مرحبا (بالعالم) 123 and back again."},
  };
  for (const GoldenText& golden : texts) {
    CheckGolden(DrawText(renderer, golden.text, 1), golden.name + "-1.00");
    CheckGolden(DrawText(renderer, golden.text, 1.25F), golden.name + "-1.25");
  }
}

// Each corner round in its own way, with and without a border, which must stay as wide along them.
TEST_CASE("corners match the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  constexpr Color kFill{.red = 0.2F, .green = 0.4F, .blue = 0.9F, .alpha = 1};
  for (const auto& [name, scale] : {std::pair{"corners-1.00", 1.0F}, {"corners-1.25", 1.25F}}) {
    const auto side = [scale](float length) {
      return static_cast<uint32_t>(std::lround(length * scale));
    };
    Frame frame{.pixel_size = {side(80), side(40)}, .scale = scale, .background = {1, 1, 1, 1}};
    frame.items = {
      RoundedRect{.rect = {4, 4, 32, 32}, .fill = kFill, .corners = Corners{0, 4, 16, 8}},
      RoundedRect{.rect = {44, 4, 32, 32},
                  .fill = kFill,
                  .border_width = 2,
                  .border_color = {.alpha = 1},
                  .corners = Corners{12, 0, 0, 12}}};
    CheckGolden(renderer.Draw(frame), name);
  }
}

// A tick and the arrow of a select, whose joints and slanted edges single pixels do not show.
TEST_CASE("strokes match the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  for (const auto& [name, scale] : {std::pair{"strokes-1.00", 1.0F}, {"strokes-1.25", 1.25F}}) {
    const auto side = [scale](float length) {
      return static_cast<uint32_t>(std::lround(length * scale));
    };
    Frame frame{.pixel_size = {side(48), side(24)}, .scale = scale, .background = {1, 1, 1, 1}};
    frame.items = {Stroke{{6, 12}, {10, 16}, 2, {.alpha = 1}},
                   Stroke{{10, 16}, {18, 8}, 2, {.alpha = 1}},
                   Stroke{{30, 10}, {35, 15}, 1.5F, {.alpha = 1}},
                   Stroke{{35, 15}, {40, 10}, 1.5F, {.alpha = 1}}};
    CheckGolden(renderer.Draw(frame), name);
  }
}

// Off and on, enabled and disabled, one with the focus ring and one with a label of two lines.
TEST_CASE("checkboxes and switches match the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  const auto row = [](bool disabled) {
    return Row({.gap = 8}, Checkbox({.label = "Off", .disabled = disabled}),
               Checkbox({.checked = Signal(true), .label = "On", .disabled = disabled}),
               Switch({.label = "Off", .disabled = disabled}),
               Switch({.on = Signal(true), .label = "On", .disabled = disabled}));
  };
  TestWindow window(
    Column({.gap = 4, .padding = 8}, row(false), row(true),
           Checkbox({.checked = Signal(true),
                     .label = "A label that is long enough to wrap onto a second line"}),
           Switch({.label = "A label that is long enough to wrap onto a second line"})));
  window.Paint(kToggles.width, kToggles.height);
  window.root.OnFocusChange(true);
  window.root.OnKey({.key = Key::kTab});
  for (const auto& [theme, colors] :
       {std::pair{"light", &kLightTheme}, std::pair{"dark", &kDarkTheme}}) {
    window.root.set_theme(*colors);
    for (const auto& [suffix, scale] : {std::pair{"-1.00", 1.0F}, std::pair{"-1.25", 1.25F}}) {
      Frame frame = window.Paint(kToggles.width, kToggles.height, scale);
      frame.pixel_size = {static_cast<uint32_t>(std::lround(kToggles.width * scale)),
                          static_cast<uint32_t>(std::lround(kToggles.height * scale))};
      CheckGolden(renderer.Draw(frame), std::string("toggles-") + theme + suffix);
    }
  }
}

// Sliders, progress bars and the scrollbar of a Scroll, with the focus ring on the first slider.
TEST_CASE("sliders, progress bars and scrollbars match the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  TestWindow window(Column(
    {.gap = 4, .padding = 8}, Slider({.value = Signal(0.3)}),
    Slider({.value = Signal(0.7), .disabled = true}), ProgressBar({.value = 0.6}), ProgressBar({}),
    Grow(Scroll(Column({.gap = 4}, Text("One"), Text("Two"), Text("Three"), Text("Four"))))));
  window.Paint(kRanges.width, kRanges.height);
  window.root.OnFocusChange(true);
  window.root.OnKey({.key = Key::kTab});
  for (const auto& [name, scale] : {std::pair{"ranges-1.00", 1.0F}, {"ranges-1.25", 1.25F}}) {
    Frame frame = window.Paint(kRanges.width, kRanges.height, scale);
    frame.pixel_size = {static_cast<uint32_t>(std::lround(kRanges.width * scale)),
                        static_cast<uint32_t>(std::lround(kRanges.height * scale))};
    CheckGolden(renderer.Draw(frame), name);
  }
}

// The marks on both parts of the track, enabled and disabled.
TEST_CASE("the marks of a slider match the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  constexpr Size kSize{.width = 200, .height = 68};
  const auto slider = [](bool disabled) {
    return Slider({.value = Signal(3.0), .max = 6, .step = 1, .marks = true, .disabled = disabled});
  };
  TestWindow window(Column({.gap = 4, .padding = 8}, slider(false), slider(true)));
  for (const auto& [theme, colors] :
       {std::pair{"light", &kLightTheme}, std::pair{"dark", &kDarkTheme}}) {
    window.root.set_theme(*colors);
    for (const auto& [suffix, scale] : {std::pair{"-1.00", 1.0F}, std::pair{"-1.25", 1.25F}}) {
      Frame frame = window.Paint(kSize.width, kSize.height, scale);
      frame.pixel_size = {static_cast<uint32_t>(std::lround(kSize.width * scale)),
                          static_cast<uint32_t>(std::lround(kSize.height * scale))};
      CheckGolden(renderer.Draw(frame), std::string("marks-") + theme + suffix);
    }
  }
}

// A slider on a track of the app, with its line on a dark, a light and a colored part of that, with
// the focus ring, and disabled.
TEST_CASE("sliders on a track of the app match the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  constexpr Size kSize{.width = 200, .height = 150};
  const auto slider = [](double value, bool disabled = false) {
    const auto part = [](Color color) {
      return Grow(Box({.fill = color, .height = 24}, Text("")));
    };
    return Slider({.value = Signal(value), .disabled = disabled},
                  Row({}, part({0, 0, 0, 1}), part({1, 1, 1, 1}), part({0.9F, 0.3F, 0.1F, 1})));
  };
  TestWindow window(
    Column({.gap = 2, .padding = 6}, slider(0.5), slider(0), slider(0.8), slider(0.8, true)));
  window.root.OnFocusChange(true);
  window.root.OnKey({.key = Key::kTab});
  for (const auto& [theme, colors] :
       {std::pair{"light", &kLightTheme}, std::pair{"dark", &kDarkTheme}}) {
    window.root.set_theme(*colors);
    for (const auto& [suffix, scale] : {std::pair{"-1.00", 1.0F}, std::pair{"-1.25", 1.25F}}) {
      Frame frame = window.Paint(kSize.width, kSize.height, scale);
      frame.pixel_size = {static_cast<uint32_t>(std::lround(kSize.width * scale)),
                          static_cast<uint32_t>(std::lround(kSize.height * scale))};
      CheckGolden(renderer.Draw(frame), std::string("own-track-") + theme + suffix);
    }
  }
}

// The streak in the middle of the line, and leaving it at the right.
TEST_CASE("a loading line matches the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  constexpr Size kSize{.width = 200, .height = 16};
  TestWindow window(Column({.padding = 7}, LoadingLine({.active = true})));
  window.Paint(kSize.width, kSize.height);
  for (const auto& [name, scale] : {std::pair{"loading-1.00", 1.0F}, {"loading-1.25", 1.25F}}) {
    window.host.now += std::chrono::milliseconds(500);
    Frame frame = window.Paint(kSize.width, kSize.height, scale);
    frame.pixel_size = {static_cast<uint32_t>(std::lround(kSize.width * scale)),
                        static_cast<uint32_t>(std::lround(kSize.height * scale))};
    CheckGolden(renderer.Draw(frame), name);
  }
}

// A color wheel of sorts, that fades to nothing at its round edge.
std::shared_ptr<const Bitmap> MakeDisc(uint32_t width, uint32_t height) {
  std::vector<uint8_t> pixels;
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; ++x) {
      const float across = ((static_cast<float>(x) + 0.5F) * 2 / static_cast<float>(width)) - 1;
      const float down = ((static_cast<float>(y) + 0.5F) * 2 / static_cast<float>(height)) - 1;
      const float alpha = std::clamp((1 - std::hypot(across, down)) * 3, 0.0F, 1.0F);
      for (const float channel : {(across + 1) / 2, (down + 1) / 2, 0.5F, 1.0F}) {
        pixels.push_back(static_cast<uint8_t>(std::lround(channel * alpha * 255)));
      }
    }
  }
  return std::make_shared<const Bitmap>(PixelSize{width, height}, BitmapFormat::kRgba,
                                        std::move(pixels));
}

// A ring of `side` pixels, antialiased as a decoded icon is.
std::shared_ptr<const Bitmap> MakeRing(uint32_t side) {
  std::vector<uint8_t> coverage;
  const float middle = static_cast<float>(side) / 2;
  for (uint32_t y = 0; y < side; ++y) {
    for (uint32_t x = 0; x < side; ++x) {
      const float distance =
        std::hypot(static_cast<float>(x) + 0.5F - middle, static_cast<float>(y) + 0.5F - middle);
      const float inside = std::clamp(middle - distance, 0.0F, 1.0F) *
                           std::clamp(distance - (middle * 0.6F) + 0.5F, 0.0F, 1.0F);
      coverage.push_back(static_cast<uint8_t>(std::lround(inside * 255)));
    }
  }
  return std::make_shared<const Bitmap>(PixelSize{side, side}, BitmapFormat::kMask,
                                        std::move(coverage));
}

// A picture at its size at scale 1 and stretched at 1.25, a mask of the exact size at both scales,
// and the same mask stretched.
TEST_CASE("pictures match the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  const auto disc = MakeDisc(48, 32);
  for (const auto& [name, scale] : {std::pair{"pictures-1.00", 1.0F}, {"pictures-1.25", 1.25F}}) {
    const auto side = [scale](float length) {
      return static_cast<uint32_t>(std::lround(length * scale));
    };
    const auto ring = MakeRing(side(16));
    Frame frame{.pixel_size = {side(112), side(40)}, .scale = scale, .background = {1, 1, 1, 1}};
    frame.items = {Picture{.bitmap = disc, .rect = {4, 4, 48, 32}},
                   Picture{.bitmap = ring, .rect = {60, 12, 16, 16}, .color = {0, 0, 1, 1}},
                   Picture{.bitmap = ring, .rect = {80, 4, 32, 32}, .color = {1, 0, 0, 0.75F}}};
    CheckGolden(renderer.Draw(frame), name);
  }
}

TEST_CASE("decomposed Vietnamese looks the same as composed") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  const Snapshot composed = DrawText(renderer, "Ti\u1EBFng Vi\u1EC7t", 1.25F);
  const Snapshot decomposed = DrawText(renderer, "Tie\u0302\u0301ng Vie\u0323\u0302t", 1.25F);
  CHECK(composed.rgba == decomposed.rgba);
}

// A sidebar, and a card with a line between its settings.
TEST_CASE("cards match the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  const auto setting = [](std::string name, bool on) {
    return Box({.padding = {.left = 12, .top = 8, .right = 8, .bottom = 8}},
               Row({.gap = 8, .align = Align::kCenter},
                   Grow(Column({}, Text(std::move(name)),
                               Text("Details", {.size = 11, .color = ThemeColor::kSecondaryText}))),
                   Switch({.on = Signal(on)})));
  };
  TestWindow window(Row(
    {}, Box({.fill = ThemeColor::kSidebar, .padding = Insets::All(8), .width = 60}, Text("Page")),
    Grow(Column(
      {.padding = 8},
      Box({.fill = ThemeColor::kCard, .border = ThemeColor::kBorder, .radius = 10},
          Column({}, setting("Shortcuts", true), Separator(), setting("Spelling", false)))))));
  for (const auto& [theme, colors] :
       {std::pair{"light", &kLightTheme}, std::pair{"dark", &kDarkTheme}}) {
    window.root.set_theme(*colors);
    for (const auto& [suffix, scale] : {std::pair{"-1.00", 1.0F}, std::pair{"-1.25", 1.25F}}) {
      Frame frame = window.Paint(kCard.width, kCard.height, scale);
      frame.pixel_size = {static_cast<uint32_t>(std::lround(kCard.width * scale)),
                          static_cast<uint32_t>(std::lround(kCard.height * scale))};
      CheckGolden(renderer.Draw(frame), std::string("card-") + theme + suffix);
    }
  }
}

// A chosen item, one under the pointer and a plain one, with the focus ring around all.
TEST_CASE("choice grids match the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  const auto tile = [](Color color) {
    return [color] {
      return Box({.fill = color, .border = ThemeColor::kBorder, .radius = 6, .height = 30},
                 Column({}));
    };
  };
  TestWindow window(Column({}, ChoiceGrid({.items = {{"Light", tile({.red = 0.9F, .green = 0.9F})},
                                                     {"Dark", tile({.blue = 0.3F})},
                                                     {"Custom", tile({.red = 0.5F})}},
                                           .selected = Signal(0),
                                           .columns = 3,
                                           .gap = 4,
                                           .radius = 6})));
  window.Paint(kSize.width, kSize.height);
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  Send(window, PointerAction::kMove, kSize.width / 2, 20);
  for (const auto& [theme, colors] :
       {std::pair{"light", &kLightTheme}, std::pair{"dark", &kDarkTheme}}) {
    window.root.set_theme(*colors);
    for (const auto& [suffix, scale] : {std::pair{"-1.00", 1.0F}, std::pair{"-1.25", 1.25F}}) {
      Frame frame = window.Paint(kSize.width, kSize.height, scale);
      frame.pixel_size = {static_cast<uint32_t>(std::lround(kSize.width * scale)),
                          static_cast<uint32_t>(std::lround(kSize.height * scale))};
      CheckGolden(renderer.Draw(frame), std::string("choice-grid-") + theme + suffix);
    }
  }
}

// Dots that lie over each other in the middle of a card, and a mark in its corner.
TEST_CASE("stacks match the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  const auto dot = [](Color color, float left) {
    return Box(
      {.padding = {.left = left}},
      Box({.fill = color, .border = ThemeColor::kText, .radius = 10, .width = 20, .height = 20},
          Column({})));
  };
  TestWindow window(Box(
    {.padding = Insets::All(8)},
    Stack(
      {},
      Box({.fill = ThemeColor::kCard, .border = ThemeColor::kBorder, .radius = 10}, Text("Back")),
      Column({.align = Align::kCenter, .justify = Justify::kCenter},
             Stack({.horizontal = Align::kStart}, dot({.red = 0.9F, .green = 0.3F}, 0),
                   dot({.green = 0.7F, .blue = 0.4F}, 12), dot({.blue = 0.9F}, 24))),
      Row({.align = Align::kEnd, .justify = Justify::kEnd}, Text("Corner")))));
  for (const auto& [suffix, scale] : {std::pair{"1.00", 1.0F}, std::pair{"1.25", 1.25F}}) {
    Frame frame = window.Paint(kSize.width, kSize.height, scale);
    frame.pixel_size = {static_cast<uint32_t>(std::lround(kSize.width * scale)),
                        static_cast<uint32_t>(std::lround(kSize.height * scale))};
    CheckGolden(renderer.Draw(frame), std::string("stack-") + suffix);
  }
}

// A row dragged out of a card, over its edge and what is below it, with its shadow. The other row
// has made room, and the line between the two places stays.
TEST_CASE("a dragged row matches the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  TestWindow window(Column(
    {.gap = 8, .padding = 24},
    Box({.fill = ThemeColor::kCard, .border = ThemeColor::kBorder, .radius = 10},
        Reorderable(
          std::vector<std::string>{"One", "Two"}, [](const std::string& name) { return name; },
          [](const Signal<std::string>& name) {
            return Box({.padding = Insets::All(8)},
                       Row({}, Grow(Text(name)), DragHandle(Text("="))));
          },
          {.separators = true})),
    Text("Text below")));
  window.Paint(kDrag.width, kDrag.height);
  Press(window, 180, 40);
  Send(window, PointerAction::kMove, 172, 90);
  window.Paint(kDrag.width, kDrag.height);
  window.host.now += std::chrono::seconds(1);
  for (const auto& [theme, colors] :
       {std::pair{"light", &kLightTheme}, std::pair{"dark", &kDarkTheme}}) {
    window.root.set_theme(*colors);
    for (const auto& [suffix, scale] : {std::pair{"-1.00", 1.0F}, std::pair{"-1.25", 1.25F}}) {
      Frame frame = window.Paint(kDrag.width, kDrag.height, scale);
      frame.pixel_size = {static_cast<uint32_t>(std::lround(kDrag.width * scale)),
                          static_cast<uint32_t>(std::lround(kDrag.height * scale))};
      CheckGolden(renderer.Draw(frame), std::string("drag-") + theme + suffix);
    }
  }
}

// The actions beside a row while they grow, while it is open, and once letting go would run one.
TEST_CASE("a swiped row matches the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  const ImageSource icon = ImageSource::Bytes(
    R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16"><path d="M2 2h12v12H2z"/></svg>)");
  for (const auto& [name, theme, scale, distance] :
       {std::tuple{"swipe-part-1.25", &kLightTheme, 1.25F, 60.0F},
        {"swipe-open-1.00", &kLightTheme, 1.0F, 156.0F},
        {"swipe-open-dark-1.25", &kDarkTheme, 1.25F, 156.0F},
        {"swipe-full-1.00", &kDarkTheme, 1.0F, 220.0F}}) {
    TestWindow window(Swipeable(
      {.trailing = {{.label = "Snooze",
                     .icon = icon,
                     .color = Color{.red = 1, .green = 0.71F, .blue = 0.42F}},
                    {.label = "Delete", .icon = icon, .color = Color{.red = 0.7F, .blue = 0.2F}}}},
      Box({.padding = Insets::All(12)}, Text("Plans for the hike this weekend"))));
    window.root.set_theme(*theme);
    window.Paint(kSwipe.width, kSwipe.height);
    window.root.OnScroll(
      {.position = {.x = 10, .y = 10}, .delta = {.x = distance}, .fingers = true});
    window.Paint(kSwipe.width, kSwipe.height, scale);
    window.host.RunJobs();
    window.host.now += std::chrono::seconds(1);
    Frame frame = window.Paint(kSwipe.width, kSwipe.height, scale);
    frame.pixel_size = {static_cast<uint32_t>(std::lround(kSwipe.width * scale)),
                        static_cast<uint32_t>(std::lround(kSwipe.height * scale))};
    CheckGolden(renderer.Draw(frame), name);
  }
}

// A panel that is docked, and one that floats with its shadow over the content.
TEST_CASE("side panels match the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  for (const auto& [name, theme, scale, pinned] :
       {std::tuple{"panel-docked-1.00", &kLightTheme, 1.0F, true},
        {"panel-docked-dark-1.25", &kDarkTheme, 1.25F, true},
        {"panel-floating-1.25", &kLightTheme, 1.25F, false},
        {"panel-floating-dark-1.00", &kDarkTheme, 1.0F, false}}) {
    TestWindow window(SidePanel({.pinned = Signal<bool>(pinned)},
                                Box({.padding = Insets::All(12), .width = 100}, Text("Inbox")),
                                Box({.padding = Insets::All(12)}, Text("Plans for the hike"))));
    window.root.set_theme(*theme);
    window.Paint(kSidePanel.width, kSidePanel.height);
    Send(window, PointerAction::kMove, 2, 60);
    window.host.now += std::chrono::seconds(1);
    Frame frame = window.Paint(kSidePanel.width, kSidePanel.height, scale);
    frame.pixel_size = {static_cast<uint32_t>(std::lround(kSidePanel.width * scale)),
                        static_cast<uint32_t>(std::lround(kSidePanel.height * scale))};
    CheckGolden(renderer.Draw(frame), name);
  }
}

// A menu button, and the tooltip of a button, which is drawn over what is below it.
TEST_CASE("menu buttons and tooltips match the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  TestWindow window(Column(
    {.gap = 8, .padding = 8, .align = Align::kStart},
    Row({.gap = 8}, MenuButton({.label = "File"}), MenuButton({.label = "Edit", .disabled = true}),
        Tooltip(Button({.label = "Save"}),
                "Writes the file to the disk. A long text wraps, such as this one.")),
    Text("The text below is covered")));
  window.Paint(kTips.width, kTips.height);
  Send(window, PointerAction::kMove, 186, 22);
  window.host.now += std::chrono::seconds(1);
  for (const auto& [name, scale] : {std::pair{"tooltip-1.00", 1.0F}, {"tooltip-1.25", 1.25F}}) {
    Frame frame = window.Paint(kTips.width, kTips.height, scale);
    frame.pixel_size = {static_cast<uint32_t>(std::lround(kTips.width * scale)),
                        static_cast<uint32_t>(std::lround(kTips.height * scale))};
    CheckGolden(renderer.Draw(frame), name);
  }
}

// The title bar in use, with the pointer on the button that closes, and of a window that is not in
// use and maximized, whose title does not fit.
TEST_CASE("title bars match the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  const WindowFrameState used{
    .title_bar = true,
    .active = true,
    .resizable = {.top = true, .bottom = true, .left = true, .right = true}};
  const WindowFrameState unused{.title_bar = true, .maximized = true};
  for (const auto& [name, theme, frame_state, title, scale] :
       {std::tuple{"title-light-1.00", &kLightTheme, used, "Notes", 1.0F},
        {"title-dark-1.25", &kDarkTheme, used, "Notes", 1.25F},
        {"title-inactive-1.25", &kLightTheme, unused, "Everything that is to be done this week",
         1.25F}}) {
    TestWindow window(Column({.padding = 8}, Text("The content below")));
    window.root.set_theme(*theme);
    window.root.set_frame(frame_state);
    window.root.set_title(title);
    window.Paint(kTitled.width, kTitled.height);
    if (frame_state.active) {
      Send(window, PointerAction::kMove, kTitled.width - 18, 18);
    }
    Frame frame = window.Paint(kTitled.width, kTitled.height, scale);
    frame.pixel_size = {static_cast<uint32_t>(std::lround(kTitled.width * scale)),
                        static_cast<uint32_t>(std::lround(kTitled.height * scale))};
    CheckGolden(renderer.Draw(frame), name);
  }
}

// A focused area with a selection across lines and a composition, scrolled, and an empty one.
TEST_CASE("text areas match the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  const std::string text =
    "Đầu trang.\nẰng ẵng, dòng này đủ dài để phải xuống dòng.\n\nHết ở đây rồi.";
  TestWindow window(
    Column({.gap = 8, .padding = 8},
           TextArea({.value = Signal<std::string>(text), .scrollbar = ScrollbarMode::kAlways}),
           TextArea({.placeholder = std::string("Your note, longer than one line of the area"),
                     .rows = 2})));
  window.Paint(kAreas.width, kAreas.height);
  window.root.OnFocusChange(true);
  window.root.OnKey({.key = Key::kTab});
  window.Paint(kAreas.width, kAreas.height);
  window.root.OnKey({.key = Key::kUp, .modifiers = {.shift = true}});
  window.root.OnKey({.key = Key::kUp, .modifiers = {.shift = true}});
  const auto check = [&renderer, &window](const std::string& name, float scale) {
    Frame frame = window.Paint(kAreas.width, kAreas.height, scale);
    frame.pixel_size = {static_cast<uint32_t>(std::lround(kAreas.width * scale)),
                        static_cast<uint32_t>(std::lround(kAreas.height * scale))};
    CheckGolden(renderer.Draw(frame), name);
  };
  check("area-1.00", 1);
  check("area-1.25", 1.25F);
  window.root.OnKey({.key = Key::kEnd, .modifiers = {.control = true}});
  window.root.OnTextInput({.preedit = " Đang gõ một câu tiếng Việt dài",
                           .preedit_cursor = TextRange{.begin = 9, .end = 9}});
  check("area-preedit-1.25", 1.25F);
}

// Several styles in wrapped lines, with a selection over them.
TEST_CASE("rich texts match the golden images") {
  const TestRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  TestWindow window(Column(
    {.padding = 8},
    RichText(
      std::vector<TextPart>{{.text = "Some text "},
                            {.text = "bold and large", .size = 20, .weight = 700},
                            {.text = ", then "},
                            {.text = "a long underlined part", .color = kRed, .underline = true},
                            {.text = " and "},
                            {.text = "struck out", .strikethrough = true},
                            {.text = " or "},
                            {.text = "on a fill", .background = ThemeColor::kBorder}},
      {.text = {.selectable = true}})));
  window.root.OnFocusChange(true);
  window.Paint(kRich.width, kRich.height);
  Press(window, 60, 20);
  Send(window, PointerAction::kMove, 120, 50);
  Release(window, 120, 50);
  for (const auto& [name, scale] :
       {std::pair("rich-text-1.00", 1.0F), std::pair("rich-text-1.25", 1.25F)}) {
    Frame frame = window.Paint(kRich.width, kRich.height, scale);
    frame.pixel_size = {static_cast<uint32_t>(std::lround(kRich.width * scale)),
                        static_cast<uint32_t>(std::lround(kRich.height * scale))};
    CheckGolden(renderer.Draw(frame), name);
  }
}

}  // namespace
}  // namespace mimikit
