#include "gif_builder.hpp"

#include <algorithm>
#include <map>
#include <string_view>

#include <doctest/doctest.h>

namespace mimikit {
namespace {

using Bytes = std::vector<std::byte>;

void Put(Bytes& out, int byte) { out.push_back(static_cast<std::byte>(byte)); }

void PutWord(Bytes& out, int value) {
  Put(out, value & 0xFF);
  Put(out, value >> 8 & 0xFF);
}

void PutText(Bytes& out, std::string_view text) {
  for (const char c : text) {
    Put(out, static_cast<uint8_t>(c));
  }
}

// The bits of the size of a table that holds `colors`.
int TableBits(size_t colors) {
  int bits = 0;
  while ((size_t{2} << bits) < colors) {
    ++bits;
  }
  return bits;
}

void PutPalette(Bytes& out, const GifPalette& palette) {
  for (size_t i = 0; i < (size_t{2} << TableBits(palette.size())); ++i) {
    for (const uint8_t channel : i < palette.size() ? palette[i] : GifColor{}) {
      Put(out, channel);
    }
  }
}

void PutImage(Bytes& out, const GifImage& image, const GifFile& file) {
  if (file.version == '9') {
    Put(out, 0x21);
    Put(out, 0xF9);
    Put(out, 4);
    Put(out, (image.disposal << 2) | (image.transparent ? 1 : 0));
    PutWord(out, image.delay);
    Put(out, image.transparent.value_or(0));
    Put(out, 0);
  }
  Put(out, 0x2C);
  PutWord(out, image.left);
  PutWord(out, image.top);
  PutWord(out, image.width);
  PutWord(out, image.height);
  const int local = image.palette.empty() ? 0 : 0x80 | TableBits(image.palette.size());
  Put(out, local | (image.interlaced ? 0x40 : 0));
  if (!image.palette.empty()) {
    PutPalette(out, image.palette);
  }

  std::pair<int, std::vector<uint8_t>> data;
  if (image.data) {
    data = *image.data;
  } else {
    const GifPalette& palette = image.palette.empty() ? file.palette : image.palette;
    std::vector<uint8_t> indices = image.indices;
    indices.resize(static_cast<size_t>(image.width) * static_cast<size_t>(image.height));
    const int largest = indices.empty() ? 0 : *std::ranges::max_element(indices);
    int min_code_size = 2;
    while ((1 << min_code_size) <= largest || (size_t{1} << min_code_size) < palette.size()) {
      ++min_code_size;
    }
    data = {min_code_size, LiteralCodes(indices, min_code_size)};
  }
  Put(out, data.first);
  for (size_t at = 0; at < data.second.size(); at += 255) {
    const size_t length = std::min<size_t>(255, data.second.size() - at);
    Put(out, static_cast<int>(length));
    for (size_t i = 0; i < length; ++i) {
      Put(out, data.second[at + i]);
    }
  }
  Put(out, 0);
}

}  // namespace

std::vector<uint8_t> GifPixels(std::string_view letters) {
  std::vector<uint8_t> pixels;
  for (const char letter : letters) {
    for (const char channel : std::string_view("rgb")) {
      pixels.push_back(letter == 'w' || letter == channel ? 255 : 0);
    }
    pixels.push_back(letter == '.' ? 0 : 255);
  }
  return pixels;
}

std::vector<uint8_t> PackCodes(const std::vector<std::pair<int, int>>& codes) {
  std::vector<uint8_t> packed;
  uint32_t bits = 0;
  int count = 0;
  for (const auto& [code, width] : codes) {
    bits |= static_cast<uint32_t>(code) << count;
    for (count += width; count >= 8; count -= 8) {
      packed.push_back(static_cast<uint8_t>(bits & 0xFF));
      bits >>= 8;
    }
  }
  if (count > 0) {
    packed.push_back(static_cast<uint8_t>(bits & 0xFF));
  }
  return packed;
}

std::vector<uint8_t> LiteralCodes(const std::vector<uint8_t>& indices, int min_code_size,
                                  std::optional<int> clear_every, const std::vector<int>& extra) {
  const int clear = 1 << min_code_size;
  const int every = clear_every.value_or(clear - 2);
  std::vector<std::pair<int, int>> codes;
  int width = min_code_size + 1;
  int next = clear + 2;
  int since_clear = 0;
  // Writes a code, and counts the string that the decoder adds for it.
  const auto put = [&](int code) {
    codes.emplace_back(code, width);
    if (since_clear++ > 0 && next < 4096 && ++next == (1 << width) && width < 12) {
      ++width;
    }
  };
  const auto put_clear = [&] {
    codes.emplace_back(clear, width);
    width = min_code_size + 1;
    next = clear + 2;
    since_clear = 0;
  };
  put_clear();
  for (const uint8_t index : indices) {
    if (every > 0 && since_clear == every) {
      put_clear();
    }
    put(index);
  }
  for (const int code : extra) {
    put(code);
  }
  codes.emplace_back(clear + 1, width);
  return PackCodes(codes);
}

std::vector<uint8_t> CompressLzw(const std::vector<uint8_t>& indices, int min_code_size,
                                 bool clear_when_full) {
  const int clear = 1 << min_code_size;
  int width = min_code_size + 1;
  int next = clear + 2;
  std::map<std::pair<int, uint8_t>, int> table;  // A string and one more index, to their code.
  std::vector<std::pair<int, int>> codes{{clear, width}};
  int string = -1;  // What was read and is not written yet.
  for (const uint8_t index : indices) {
    if (string < 0) {
      string = index;
      continue;
    }
    if (const auto known = table.find({string, index}); known != table.end()) {
      string = known->second;
      continue;
    }
    codes.emplace_back(string, width);
    if (next < 4096) {
      table[{string, index}] = next;
      if (next++ == (1 << width) && width < 12) {
        ++width;
      }
    } else if (clear_when_full) {
      codes.emplace_back(clear, width);
      table.clear();
      width = min_code_size + 1;
      next = clear + 2;
    }
    string = index;
  }
  if (string >= 0) {
    codes.emplace_back(string, width);
    // The decoder adds a string for this code too, and may widen the codes for it.
    if (next == (1 << width) && width < 12) {
      ++width;
    }
  }
  codes.emplace_back(clear + 1, width);
  return PackCodes(codes);
}

std::vector<std::byte> MakeGif(const GifFile& file) {
  Bytes out;
  PutText(out, "GIF8");
  Put(out, file.version);
  Put(out, 'a');
  PutWord(out, file.width);
  PutWord(out, file.height);
  Put(out, file.palette.empty() ? 0 : 0x80 | TableBits(file.palette.size()));
  Put(out, 0);  // The background color.
  Put(out, 0);  // The aspect ratio.
  if (!file.palette.empty()) {
    PutPalette(out, file.palette);
  }
  if (file.loops) {
    Put(out, 0x21);
    Put(out, 0xFF);
    Put(out, 11);
    PutText(out, "NETSCAPE2.0");
    Put(out, 3);
    Put(out, 1);
    PutWord(out, *file.loops);
    Put(out, 0);
  }
  for (const GifImage& image : file.images) {
    PutImage(out, image, file);
  }
  if (file.trailer) {
    Put(out, 0x3B);
  }
  return out;
}

}  // namespace mimikit
