#ifndef MIMIKIT_TESTS_WEBP_BUILDER_HPP_
#define MIMIKIT_TESTS_WEBP_BUILDER_HPP_

// Writes animated WebP files for tests, with libwebpmux.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace mimikit {

struct WebpFrame {
  std::vector<uint8_t> pixels{};  // Straight RGBA of the whole canvas.
  int duration = 100;             // In milliseconds.
};

// A lossless animation. The encoder merges equal frames that follow each other.
std::vector<std::byte> MakeAnimatedWebp(int width, int height, const std::vector<WebpFrame>& frames,
                                        int loops = 0);

// A frame of a part of the canvas, at an even offset.
struct WebpPart {
  int x = 0;
  int y = 0;
  int width = 2;
  int height = 2;
  std::vector<uint8_t> pixels{};  // Straight RGBA of the part.
};

// A lossless animation of those parts, which the encoder of MakeAnimatedWebp cannot say.
std::vector<std::byte> MakeWebpOfParts(int width, int height, const std::vector<WebpPart>& parts);

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_WEBP_BUILDER_HPP_
