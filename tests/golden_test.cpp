// Compares whole pictures of text with the ones in tests/golden, on lavapipe and with fixed fonts.
// See "Golden images" in docs/development.md for how to update them.

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "renderer/renderer.hpp"
#include "scene/frame.hpp"
#include "test_fonts.hpp"
#include "text/shaper.hpp"
#include "text/text_layout.hpp"
#include "ui_test.hpp"
#include "validated_renderer.hpp"

namespace mimikit {
namespace {

// How far a channel may be off: blending is rounded differently by other CPUs.
constexpr int kTolerance = 2;

constexpr Size kSize{.width = 240, .height = 88};
constexpr Size kToggles{.width = 344, .height = 168};
constexpr Size kRanges{.width = 200, .height = 136};
constexpr Size kTips{.width = 336, .height = 104};

// Draws `text` in black on white, wrapped to the frame.
Snapshot DrawText(const ValidatedRenderer& renderer, std::string_view text, float scale) {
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
    const auto output = std::filesystem::temp_directory_path() / ("mimikit-" + name + ".ppm");
    std::ofstream(output, std::ios::binary) << actual;
    FAIL_CHECK(name << ": " << differences << " bytes differ, see " << output.string());
  }
}

struct GoldenText {
  std::string name;
  std::string_view text;
};

TEST_CASE("text matches the golden images") {
  const ValidatedRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  const std::vector<GoldenText> texts = {
    {"vietnamese", "Tiếng Việt có dấu: ằ ẵ ặ ễ ộ ử ỹ Đ. Chữ dài thì tự xuống dòng."},
    {"emoji", "Xin chào 👋🏽 cả nhà 👨‍👩‍👧 1 ❤️ 2 ❤︎ hết"},
    {"arabic", "Chữ Ả Rập: مرحبا (بالعالم) 123 rồi quay lại."},
  };
  for (const GoldenText& golden : texts) {
    CheckGolden(DrawText(renderer, golden.text, 1), golden.name + "-1.00");
    CheckGolden(DrawText(renderer, golden.text, 1.25F), golden.name + "-1.25");
  }
}

// A tick and the arrow of a select, whose joints and slanted edges single pixels do not show.
TEST_CASE("strokes match the golden images") {
  const ValidatedRenderer renderer;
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
  const ValidatedRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  const auto row = [](bool disabled) {
    return Row({.gap = 8}, Checkbox({.label = "Tắt", .disabled = disabled}),
               Checkbox({.checked = Signal(true), .label = "Bật", .disabled = disabled}),
               Switch({.label = "Tắt", .disabled = disabled}),
               Switch({.on = Signal(true), .label = "Bật", .disabled = disabled}));
  };
  TestWindow window(Column(
    {.gap = 4, .padding = 8}, row(false), row(true),
    Checkbox({.checked = Signal(true), .label = "Một nhãn đủ dài để phải xuống dòng thứ hai"}),
    Switch({.label = "Một nhãn đủ dài để phải xuống dòng thứ hai"})));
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
  const ValidatedRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  TestWindow window(Column(
    {.gap = 4, .padding = 8}, Slider({.value = Signal(0.3)}),
    Slider({.value = Signal(0.7), .disabled = true}), ProgressBar({.value = 0.6}), ProgressBar({}),
    Grow(Scroll(Column({.gap = 4}, Text("Một"), Text("Hai"), Text("Ba"), Text("Bốn"))))));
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

// A menu button, and the tooltip of a button, which is drawn over what is below it.
TEST_CASE("menu buttons and tooltips match the golden images") {
  const ValidatedRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  TestWindow window(Column(
    {.gap = 8, .padding = 8, .align = Align::kStart},
    Row({.gap = 8}, MenuButton({.label = "Tệp"}), MenuButton({.label = "Sửa", .disabled = true}),
        Tooltip(Button({.label = "Lưu"}),
                "Ghi tệp xuống đĩa. Chữ dài thì tự xuống dòng như thế này.")),
    Text("Chữ ở bên dưới bị che đi")));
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

TEST_CASE("decomposed Vietnamese looks the same as composed") {
  const ValidatedRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  const Snapshot composed = DrawText(renderer, "Ti\u1EBFng Vi\u1EC7t", 1.25F);
  const Snapshot decomposed = DrawText(renderer, "Tie\u0302\u0301ng Vie\u0323\u0302t", 1.25F);
  CHECK(composed.rgba == decomposed.rgba);
}

}  // namespace
}  // namespace mimikit
