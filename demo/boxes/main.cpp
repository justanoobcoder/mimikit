// Shows rounded rectangles, to try resizing, scaling and hiding by hand and to measure start-up.
// See demo.hpp for the options.

#include <cmath>

#include "demo.hpp"
#include "mimikit/geometry.hpp"
#include "scene/frame.hpp"

namespace {

// Paints a card with a border that touches the window's edges, so that a frame stretched or cut
// off while resizing is easy to see.
void PaintBoxes(mimikit::Size size, float phase, mimikit::Frame& frame) {
  frame.background = {.red = 0.12F, .green = 0.12F, .blue = 0.18F};
  frame.items.emplace_back(
    mimikit::RoundedRect{.rect = {.width = size.width, .height = size.height},
                         .radius = 12,
                         .fill = {.red = 0.19F, .green = 0.2F, .blue = 0.27F},
                         .border_width = 2,
                         .border_color = {.red = 0.54F, .green = 0.71F, .blue = 0.98F}});
  constexpr int kCount = 6;
  const float step = size.width / (kCount + 1);
  for (int i = 0; i < kCount; ++i) {
    const auto index = static_cast<float>(i);
    const float side = step * 0.7F;
    const float bounce = std::sin(phase + index) * size.height * 0.2F;
    frame.items.emplace_back(
      mimikit::RoundedRect{.rect = {.x = (step * (index + 1)) - (side / 2),
                                    .y = ((size.height - side) / 2) + bounce,
                                    .width = side,
                                    .height = side},
                           .radius = side * index / (2 * (kCount - 1)),
                           .fill = {.red = 0.95F, .green = 0.55F, .blue = 0.66F, .alpha = 0.8F}});
  }
}

}  // namespace

int main(int argc, char** argv) {
  return demo::Run(
    argc, argv,
    {.name = "boxes", .paint = [](mimikit::Size size, float seconds, mimikit::Frame& frame) {
       PaintBoxes(size, seconds * 2, frame);
     }});
}
