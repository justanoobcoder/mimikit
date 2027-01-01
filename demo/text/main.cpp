// Shows text in the system's fonts, wrapped to the window. With --animate the text moves, which
// draws its glyphs at every subpixel position. See demo.hpp for the options.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "demo.hpp"
#include "mimikit/color.hpp"
#include "mimikit/geometry.hpp"
#include "platform/linux/fontconfig_provider.hpp"
#include "scene/frame.hpp"
#include "text/shaper.hpp"
#include "text/text_layout.hpp"

namespace {

constexpr std::string_view kText =
  "Hello! This paragraph is long enough to wrap. Drag an edge of the window to see its lines "
  "change.\n"
  "Tiếng Việt: ằ ẵ ặ ễ ộ ử ỹ\n"
  "Emoji: 👋🏽 👨‍👩‍👧 ❤️ 🇻🇳\n"
  "日本語のテキスト、한국어, 中文\n"
  "مرحبا بالعالم (123)";

constexpr mimikit::Color kTextColor{.red = 0.8F, .green = 0.84F, .blue = 0.96F};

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
  // As a widget would: the text is prepared once, and wrapped again only when its width changes.
  struct Block {
    mimikit::PreparedText text;
    std::optional<mimikit::TextLayout> layout{};
  };
  std::vector<Block> blocks;
  const Clock::time_point prepare = Clock::now();
  for (const float text_size : {14.0F, 24.0F}) {
    auto text = mimikit::PreparedText::Create(shaper, kText, {.size = text_size});
    if (!text) {
      std::cerr << text.error().message << '\n';
      return EXIT_FAILURE;
    }
    blocks.push_back({.text = *std::move(text)});
  }
  std::cout << "text prepared in " << Milliseconds(Clock::now() - prepare).count() << " ms\n";

  float wrapped_at = -1;
  bool first = true;
  const auto paint = [&](mimikit::Size size, float seconds, mimikit::Frame& frame) {
    const Clock::time_point begin = Clock::now();
    frame.background = {.red = 0.12F, .green = 0.12F, .blue = 0.18F};
    constexpr float kMargin = 16;
    const float width = std::max(size.width - (2 * kMargin), 0.0F);
    const bool resized = width != std::exchange(wrapped_at, width);
    float y = kMargin;
    for (Block& block : blocks) {
      if (resized) {
        block.layout = block.text.Wrap(width);
      }
      for (mimikit::GlyphRun& run : block.layout->GlyphRuns(
             {.x = kMargin + (std::sin(seconds) * kMargin), .y = y}, kTextColor)) {
        frame.items.emplace_back(std::move(run));
      }
      y += block.layout->size().height + kMargin;
    }
    if (std::exchange(first, false)) {
      std::cout << "first frame laid out in " << Milliseconds(Clock::now() - begin).count()
                << " ms\n";
    }
  };
  return demo::Run(argc, argv, {.name = "text", .paint = paint});
}
