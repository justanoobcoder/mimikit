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

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_WEBP_BUILDER_HPP_
