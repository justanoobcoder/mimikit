// A grid of Video widgets fed moving gradients from a background thread, as a camera viewer feeds
// its decoded frames. Written with the public headers only.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

constexpr int kColumns = 2;
constexpr int kRows = 2;
constexpr int kWidth = 320;  // Of each generated frame, in pixels.
constexpr int kHeight = 180;

// Writes a moving gradient into `pixels`, which holds kWidth by kHeight RGBA pixels. `tick` moves
// it, `seed` tells one stream from another.
void FillGradient(std::vector<std::byte>& pixels, int tick, int seed) {
  for (int y = 0; y < kHeight; ++y) {
    for (int x = 0; x < kWidth; ++x) {
      const auto red = static_cast<uint8_t>((x + tick + (seed * 50)) & 0xFF);
      const auto green = static_cast<uint8_t>((y - (tick * 2)) & 0xFF);
      const auto blue = static_cast<uint8_t>((x + y + tick) & 0xFF);
      const size_t at = ((static_cast<size_t>(y) * kWidth) + x) * 4;
      pixels[at] = std::byte{red};
      pixels[at + 1] = std::byte{green};
      pixels[at + 2] = std::byte{blue};
      pixels[at + 3] = std::byte{255};
    }
  }
}

}  // namespace

int main() {
  auto created = ui::App::Create({.id = "dev.mimikit.video"});
  if (!created) {
    std::cerr << created.error().message << '\n';
    return EXIT_FAILURE;
  }
  ui::App app = std::move(*created);

  std::vector<ui::VideoStream> streams;
  streams.reserve(kColumns * kRows);
  for (int i = 0; i < kColumns * kRows; ++i) {
    streams.push_back(ui::VideoStream::Create(app));
  }

  app.OpenWindow({.title = "Cameras", .size = {.width = 720, .height = 440}}, [&streams] {
    std::vector<ui::Element> rows;
    for (int row = 0; row < kRows; ++row) {
      std::vector<ui::Element> cells;
      for (int col = 0; col < kColumns; ++col) {
        const int i = (row * kColumns) + col;
        cells.push_back(
          ui::Grow(ui::Video(streams[static_cast<size_t>(i)],
                             {.fit = ui::Fit::kCover,
                              .radius = 10,
                              .background = ui::ThemedColor(ui::ThemeColor::kCard),
                              .accessible_name = "Camera " + std::to_string(i + 1)})));
      }
      rows.push_back(ui::Grow(ui::Row({.gap = 12}, std::move(cells))));
    }
    return ui::Column({.gap = 12, .padding = 12}, std::move(rows));
  });

  // The frames come from another thread, as an app's decoder does. PushFrame copies and converts
  // them there, then hands each to the UI thread, so the windows stay responsive.
  std::jthread feeder([&streams](const std::stop_token& stop) {
    std::vector<std::byte> pixels(static_cast<size_t>(kWidth) * kHeight * 4);
    for (int tick = 0; !stop.stop_requested(); ++tick) {
      for (size_t i = 0; i < streams.size(); ++i) {
        FillGradient(pixels, tick, static_cast<int>(i));
        static_cast<void>(
          streams[i].PushFrame(pixels, kWidth, kHeight, kWidth * 4, ui::VideoFormat::kRgba8));
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(33));  // About 30 fps.
    }
  });

  // The feeder is destroyed first, which ends it before the App and the streams go.
  return app.Run();
}
