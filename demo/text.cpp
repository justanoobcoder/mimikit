// Shows text in the system's fonts, wrapped to the window. With --animate the text moves, which
// draws its glyphs at every subpixel position. See demo.hpp for the options.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <utility>

#include "demo.hpp"
#include "mimikit/geometry.hpp"
#include "platform/linux/fontconfig_provider.hpp"
#include "scene/frame.hpp"
#include "text/shaper.hpp"
#include "text/text_layout.hpp"

namespace {

constexpr std::string_view kText =
  "Xin chào! Đây là đoạn văn tiếng Việt có đủ dấu: ằ ẵ ặ ễ ộ ử ỹ. Kéo cạnh cửa sổ để xem chữ xuống "
  "dòng.\n"
  "Emoji: 👋🏽 👨‍👩‍👧 ❤️ 🇻🇳\n"
  "日本語のテキスト、한국어, 中文\n"
  "مرحبا بالعالم (123)";

}  // namespace

int main(int argc, char** argv) {
  using Clock = std::chrono::steady_clock;
  using Milliseconds = std::chrono::duration<double, std::milli>;
  const Clock::time_point start = Clock::now();
  auto fonts = mimikit::FontconfigProvider::Create();
  if (!fonts) {
    std::cerr << fonts.error().message << '\n';
    return EXIT_FAILURE;
  }
  std::cout << "fonts loaded in " << Milliseconds(Clock::now() - start).count() << " ms\n";

  mimikit::Shaper shaper(**fonts);
  bool first = true;
  const auto paint = [&](mimikit::Size size, float seconds, mimikit::Frame& frame) {
    const Clock::time_point begin = Clock::now();
    frame.background = {.red = 0.12F, .green = 0.12F, .blue = 0.18F};
    constexpr float kMargin = 16;
    float y = kMargin;
    for (const float text_size : {14.0F, 24.0F}) {
      const auto layout = mimikit::TextLayout::Create(
        shaper, kText, {.size = text_size, .color = {.red = 0.8F, .green = 0.84F, .blue = 0.96F}},
        std::max(size.width - (2 * kMargin), 0.0F));
      if (!layout) {
        std::cerr << layout.error().message << '\n';
        return;
      }
      for (mimikit::GlyphRun& run :
           layout->GlyphRuns({.x = kMargin + (std::sin(seconds) * kMargin), .y = y})) {
        frame.items.emplace_back(std::move(run));
      }
      y += layout->size().height + kMargin;
    }
    if (std::exchange(first, false)) {
      std::cout << "first layout took " << Milliseconds(Clock::now() - begin).count() << " ms\n";
    }
  };
  return demo::Run(argc, argv, {.name = "text", .paint = paint});
}
