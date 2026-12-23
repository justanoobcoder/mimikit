#ifndef MIMIKIT_TESTS_GIF_BUILDER_HPP_
#define MIMIKIT_TESTS_GIF_BUILDER_HPP_

// Writes GIF files for tests. The image data is by default LZW that does not compress, one code a
// pixel, and CompressLzw writes it as encoders do.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace mimikit {

using GifColor = std::array<uint8_t, 3>;
using GifPalette = std::vector<GifColor>;

// Red, green, blue and white.
inline constexpr std::array<GifColor, 4> kGifColors{
  {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}}};

// The RGBA pixels of letters: r, g, b, w, and . for a transparent one.
std::vector<uint8_t> GifPixels(std::string_view letters);

struct GifImage {
  int left = 0;
  int top = 0;
  int width = 1;
  int height = 1;
  // In the order of the file, also when interlaced. The default is all 0.
  std::vector<uint8_t> indices{};
  GifPalette palette{};  // A local color table, unless empty.
  bool interlaced = false;
  std::optional<int> transparent{};
  int disposal = 0;
  int delay = 0;  // In hundredths of a second.
  // Replaces the image data: the minimum code size and the bytes before they are cut into
  // sub-blocks.
  std::optional<std::pair<int, std::vector<uint8_t>>> data{};
};

struct GifFile {
  int width = 1;
  int height = 1;
  GifPalette palette{};  // The global color table, unless empty.
  std::vector<GifImage> images{};
  std::optional<int> loops{};  // Adds the NETSCAPE2.0 extension.
  char version = '9';          // Of 87a or 89a. 87a has no extensions.
  bool trailer = true;
};

std::vector<std::byte> MakeGif(const GifFile& file);

// Packs LZW codes, each with its width in bits, the low bits first.
std::vector<uint8_t> PackCodes(const std::vector<std::pair<int, int>>& codes);

// The LZW of `indices` with a code each. A clear code comes after every `clear_every` of them, by
// default often enough that the codes never grow; with 0 only at the start, so that the table grows
// until it is full. `extra` codes follow before the end code.
std::vector<uint8_t> LiteralCodes(const std::vector<uint8_t>& indices, int min_code_size,
                                  std::optional<int> clear_every = std::nullopt,
                                  const std::vector<int>& extra = {});

// The LZW of `indices` that takes the longest string of the table each time. A full table is
// cleared, or, without `clear_when_full`, stays as it is.
std::vector<uint8_t> CompressLzw(const std::vector<uint8_t>& indices, int min_code_size,
                                 bool clear_when_full);

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_GIF_BUILDER_HPP_
