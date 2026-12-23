#include "image/gif_decoder.hpp"

#include <algorithm>
#include <cstring>
#include <string_view>
#include <utility>

#include "image/fail.hpp"
#include "image/raster.hpp"

namespace mimikit {
namespace {

constexpr uint8_t kExtension = 0x21;
constexpr uint8_t kImage = 0x2C;
constexpr uint8_t kTrailer = 0x3B;
constexpr uint8_t kGraphicControl = 0xF9;
constexpr uint8_t kPlainText = 0x01;
constexpr uint8_t kApplication = 0xFF;

constexpr const char* kCutOff = "GIF: the file is cut off";
constexpr const char* kBrokenData = "GIF: the image data is broken";

// The variable-length-code LZW of GIF, with codes of at most 12 bits. Fills `out` with color
// indices, and returns how many it wrote before the data or its end code stopped it. Returns an
// error for a code that the table does not have.
std::expected<size_t, Error> DecompressLzw(std::span<const uint8_t> data, int min_code_size,
                                           std::span<uint8_t> out) {
  constexpr int kMaxWidth = 12;
  constexpr uint32_t kTableSize = 1U << kMaxWidth;
  // A string is that of its prefix with one more index, its suffix.
  struct Entry {
    uint16_t prefix = 0;
    uint16_t length = 0;
    uint8_t first = 0;
    uint8_t suffix = 0;
  };
  std::array<Entry, kTableSize> table{};
  const uint32_t clear = 1U << min_code_size;
  const uint32_t end = clear + 1;
  for (uint32_t code = 0; code < clear; ++code) {
    const auto index = static_cast<uint8_t>(code);
    table[code] = {.length = 1, .first = index, .suffix = index};
  }

  int width = min_code_size + 1;
  uint32_t next = clear + 2;  // The code of the next string.
  int previous = -1;          // None right after a clear code.
  uint32_t bits = 0;
  int bit_count = 0;
  size_t read = 0;
  size_t written = 0;
  while (written < out.size()) {
    while (bit_count < width && read < data.size()) {
      bits |= uint32_t{data[read++]} << bit_count;
      bit_count += 8;
    }
    if (bit_count < width) {
      break;
    }
    const uint32_t code = bits & ((1U << width) - 1);
    bits >>= width;
    bit_count -= width;

    if (code == end) {
      break;
    }
    if (code == clear) {
      width = min_code_size + 1;
      next = clear + 2;
      previous = -1;
      continue;
    }
    // Only the string about to be added may be named before it is there, and only after another.
    if (previous < 0 ? code >= clear : code > next) {
      return Fail(kBrokenData);
    }
    // A full table stays as it is until a clear code.
    if (previous >= 0 && next < kTableSize) {
      const Entry& before = table[static_cast<size_t>(previous)];
      table[next] = {.prefix = static_cast<uint16_t>(previous),
                     .length = static_cast<uint16_t>(before.length + 1),
                     .first = before.first,
                     .suffix = code == next ? before.first : table[code].first};
      ++next;
      if (next == (1U << width) && width < kMaxWidth) {
        ++width;
      }
    }
    previous = static_cast<int>(code);

    // The string is found from its end.
    const size_t length = table[code].length;
    uint32_t link = code;
    for (size_t i = length; i > 0; --i) {
      if (written + i - 1 < out.size()) {
        out[written + i - 1] = table[link].suffix;
      }
      link = table[link].prefix;
    }
    written += std::min(length, out.size() - written);
  }
  return written;
}

}  // namespace

bool IsGif(std::span<const std::byte> data) {
  constexpr std::array<uint8_t, 6> kGif87{'G', 'I', 'F', '8', '7', 'a'};
  constexpr std::array<uint8_t, 6> kGif89{'G', 'I', 'F', '8', '9', 'a'};
  return StartsWith(data, kGif87) || StartsWith(data, kGif89);
}

std::expected<GifReader, Error> GifReader::Open(std::span<const std::byte> data) {
  GifReader reader;
  reader.data_ = data;
  reader.at_ = 6;  // The signature and version.
  uint32_t width = 0;
  uint32_t height = 0;
  uint8_t packed = 0;
  uint8_t background = 0;
  uint8_t aspect = 0;
  if (!reader.ReadWord(width) || !reader.ReadWord(height) || !reader.ReadByte(packed) ||
      !reader.ReadByte(background) || !reader.ReadByte(aspect)) {
    return Fail(kCutOff);
  }
  if (const auto checked = CheckSize(width, height); !checked) {
    return std::unexpected(checked.error());
  }
  reader.size_ = {.width = width, .height = height};
  reader.has_global_ = (packed & 0x80) != 0;
  if (reader.has_global_ && !reader.ReadPalette(packed & 7, reader.global_)) {
    return Fail(kCutOff);
  }
  reader.first_block_ = reader.at_;
  return reader;
}

bool GifReader::ReadByte(uint8_t& value) {
  if (at_ >= data_.size()) {
    return false;
  }
  value = std::to_integer<uint8_t>(data_[at_++]);
  return true;
}

bool GifReader::ReadWord(uint32_t& value) {
  uint8_t low = 0;
  uint8_t high = 0;
  if (!ReadByte(low) || !ReadByte(high)) {
    return false;
  }
  value = low | (uint32_t{high} << 8);
  return true;
}

bool GifReader::ReadPalette(int bits, Palette& into) {
  const size_t colors = size_t{2} << bits;
  if (data_.size() - at_ < colors * 3) {
    return false;
  }
  into = {};
  for (size_t i = 0; i < colors; ++i) {
    std::memcpy(into[i].data(), &data_[at_], 3);
    into[i][3] = 255;
    at_ += 3;
  }
  return true;
}

std::optional<std::span<const std::byte>> GifReader::ReadSubBlock() {
  uint8_t length = 0;
  if (!ReadByte(length) || data_.size() - at_ < length) {
    return std::nullopt;
  }
  const std::span<const std::byte> block = data_.subspan(at_, length);
  at_ += length;
  return block;
}

bool GifReader::ReadSubBlocks(std::vector<uint8_t>* into) {
  while (const auto block = ReadSubBlock()) {
    if (block->empty()) {
      return true;
    }
    if (into != nullptr) {
      const auto* bytes = reinterpret_cast<const uint8_t*>(block->data());
      into->insert(into->end(), bytes, bytes + block->size());
    }
  }
  return false;
}

bool GifReader::ReadExtension(Control& control) {
  uint8_t label = 0;
  if (!ReadByte(label)) {
    return false;
  }
  const auto first = ReadSubBlock();
  if (!first) {
    return false;
  }
  if (first->empty()) {
    return true;
  }
  const auto byte = [](std::span<const std::byte> block, size_t at) {
    return std::to_integer<uint32_t>(block[at]);
  };
  if (label == kGraphicControl && first->size() >= 4) {
    const uint32_t packed = byte(*first, 0);
    Disposal disposal = Disposal::kKeep;
    switch ((packed >> 2) & 7) {
      case 2:
        disposal = Disposal::kClear;
        break;
      case 3:
      case 4:  // What some encoders write for 3, and Chromium (Wuffs) and Firefox read as it.
        disposal = Disposal::kRestore;
        break;
      default:
        break;
    }
    control = {
      .transparent = (packed & 1) != 0 ? static_cast<int>(byte(*first, 3)) : -1,
      .disposal = disposal,
      // In hundredths of a second.
      .duration = std::chrono::milliseconds(10 * (byte(*first, 1) | (byte(*first, 2) << 8)))};
  } else if (label == kApplication) {
    const std::string_view name(reinterpret_cast<const char*>(first->data()), first->size());
    if (name == "NETSCAPE2.0" || name == "ANIMEXTS1.0") {
      const auto loop = ReadSubBlock();
      if (!loop) {
        return false;
      }
      if (loop->empty()) {
        return true;
      }
      if (loop->size() >= 3 && byte(*loop, 0) == 1) {
        repetitions_ = byte(*loop, 1) | (byte(*loop, 2) << 8);
      }
    }
  } else if (label == kPlainText) {
    // Text is not drawn, and takes the control that was meant for it.
    control = {};
  }
  return ReadSubBlocks(nullptr);
}

int GifReader::plays() const {
  if (!repetitions_) {
    return 1;
  }
  return *repetitions_ == 0 ? 0 : static_cast<int>(*repetitions_) + 1;
}

void GifReader::Rewind() {
  at_ = first_block_;
  frames_ = 0;
  canvas_.clear();
  drawn_ = {};
  disposal_ = Disposal::kKeep;
  saved_ = std::vector<uint8_t>();  // Unlike `= {}`, frees it.
}

std::expected<std::optional<std::chrono::milliseconds>, Error> GifReader::Next() {
  Control control;
  while (true) {
    const size_t start = at_;
    uint8_t introducer = 0;
    if (!ReadByte(introducer) || introducer == kTrailer) {
      at_ = start;  // So that the next call ends here too.
      break;
    }
    if (introducer == kImage) {
      if (const auto read = ReadImage(control); !read) {
        return std::unexpected(read.error());
      }
      ++frames_;
      return control.duration;
    }
    if (introducer != kExtension) {
      at_ = start;
      break;
    }
    if (!ReadExtension(control)) {
      return Fail(kCutOff);
    }
  }
  if (frames_ == 0) {
    return Fail("GIF: there is no image");
  }
  return std::nullopt;
}

bool GifReader::HasSeveralImages() {
  const size_t start = at_;
  Control control;
  Frame frame;
  Palette palette{};
  uint8_t min_code_size = 0;
  int images = 0;
  uint8_t introducer = 0;
  while (images < 2 && ReadByte(introducer)) {
    if (introducer == kImage && ReadImageBlocks(frame, palette, min_code_size, nullptr)) {
      ++images;
    } else if (introducer != kExtension || !ReadExtension(control)) {
      break;
    }
  }
  at_ = start;
  return images > 1;
}

std::expected<std::vector<uint8_t>, Error> GifReader::TakeFirstImage() {
  still_ = true;
  // Without an image this is an error.
  if (const auto drawn = Next(); !drawn) {
    return std::unexpected(drawn.error());
  }
  compressed_ = std::vector<uint8_t>();  // Unlike `= {}`, frees it.
  indices_ = std::vector<uint8_t>();     // Unlike `= {}`, frees it.
  return std::move(canvas_);
}

bool GifReader::ReadImageBlocks(Frame& frame, Palette& palette, uint8_t& min_code_size,
                                std::vector<uint8_t>* data) {
  uint8_t packed = 0;
  if (!ReadWord(frame.left) || !ReadWord(frame.top) || !ReadWord(frame.width) ||
      !ReadWord(frame.height) || !ReadByte(packed)) {
    return false;
  }
  frame.interlaced = (packed & 0x40) != 0;
  frame.has_palette = (packed & 0x80) != 0;
  if (frame.has_palette && !ReadPalette(packed & 7, palette)) {
    return false;
  }
  return ReadByte(min_code_size) && ReadSubBlocks(data);
}

std::expected<void, Error> GifReader::ReadImage(const Control& control) {
  Frame frame;
  Palette palette = global_;
  uint8_t min_code_size = 0;
  compressed_.clear();
  if (!ReadImageBlocks(frame, palette, min_code_size, &compressed_)) {
    return Fail(kCutOff);
  }
  if (!frame.has_palette && !has_global_) {
    return Fail("GIF: an image has no color table");
  }
  if (control.transparent >= 0) {
    palette[static_cast<size_t>(control.transparent)][3] = 0;
  }
  if (min_code_size < 2 || min_code_size > 8) {
    return Fail(kBrokenData);
  }
  // An image may reach beyond the screen, but not without bound, as all of it is decompressed.
  if (uint64_t{frame.width} * frame.height > kMaxImagePixels) {
    return Fail("GIF: an image is too large");
  }
  // Interlaced rows come out of order, so all of them are decompressed, and while animating, which
  // does so again and again, such an image is bounded as the canvas of an animation is.
  if (!still_ && frame.interlaced && uint64_t{frame.width} * frame.height > kMaxAnimationPixels) {
    return Fail("GIF: an interlaced image is too large to be animated");
  }
  // Else only the rows that reach the screen are decompressed, and what follows is not looked at.
  const Area area = Clip(frame);
  const size_t rows = frame.interlaced && area.height > 0 ? frame.height : area.height;
  indices_.resize(size_t{frame.width} * rows);
  const auto written = DecompressLzw(compressed_, min_code_size, indices_);
  if (!written) {
    return std::unexpected(written.error());
  }
  if (*written != indices_.size()) {
    return Fail(kCutOff);
  }
  canvas_.resize(size_t{size_.width} * size_.height * 4);
  Dispose();
  drawn_ = area;
  disposal_ = control.disposal;
  if (disposal_ == Disposal::kRestore && !still_) {
    Save(drawn_);
  } else {
    saved_ = std::vector<uint8_t>();  // Unlike `= {}`, frees it.
  }
  Draw(frame, palette);
  return {};
}

GifReader::Area GifReader::Clip(const Frame& frame) const {
  // An empty area has no height either, so that Dispose, Save and Restore do not touch it.
  if (frame.width == 0 || frame.left >= size_.width || frame.top >= size_.height) {
    return {};
  }
  return {.left = frame.left,
          .top = frame.top,
          .width = std::min(frame.width, size_.width - frame.left),
          .height = std::min(frame.height, size_.height - frame.top)};
}

void GifReader::Dispose() {
  if (disposal_ == Disposal::kRestore) {
    Restore(drawn_);
  } else if (disposal_ == Disposal::kClear) {
    for (size_t y = 0; y < drawn_.height; ++y) {
      const size_t at = (((drawn_.top + y) * size_.width) + drawn_.left) * 4;
      std::fill_n(&canvas_[at], drawn_.width * 4, 0);
    }
  }
}

void GifReader::Save(const Area& area) {
  saved_.resize(area.width * area.height * 4);
  for (size_t y = 0; y < area.height; ++y) {
    const size_t at = (((area.top + y) * size_.width) + area.left) * 4;
    std::copy_n(&canvas_[at], area.width * 4, &saved_[y * area.width * 4]);
  }
}

void GifReader::Restore(const Area& area) {
  for (size_t y = 0; y < area.height; ++y) {
    const size_t at = (((area.top + y) * size_.width) + area.left) * 4;
    std::copy_n(&saved_[y * area.width * 4], area.width * 4, &canvas_[at]);
  }
}

void GifReader::Draw(const Frame& frame, const Palette& palette) {
  size_t source = 0;  // The row in indices_.
  const auto draw_rows = [&](uint32_t first, uint32_t step) {
    for (uint32_t y = first; y < frame.height; y += step, ++source) {
      if (y >= drawn_.height) {
        continue;
      }
      const size_t from = source * frame.width;
      const size_t to = (((drawn_.top + y) * size_.width) + drawn_.left) * 4;
      for (size_t x = 0; x < drawn_.width; ++x) {
        const std::array<uint8_t, 4>& color = palette[indices_[from + x]];
        if (color[3] != 0) {
          std::memcpy(&canvas_[to + (x * 4)], color.data(), 4);
        }
      }
    }
  };
  if (!frame.interlaced) {
    draw_rows(0, 1);
    return;
  }
  // The four passes of an interlaced image.
  draw_rows(0, 8);
  draw_rows(4, 8);
  draw_rows(2, 4);
  draw_rows(1, 2);
}

std::expected<DecodedImage, Error> DecodeGif(std::span<const std::byte> data,
                                             const DecodeRequest& request) {
  auto reader = GifReader::Open(data);
  if (!reader) {
    return std::unexpected(reader.error());
  }
  const PixelSize natural = reader->size();
  const bool animated =
    uint64_t{natural.width} * natural.height <= kMaxAnimationPixels && reader->HasSeveralImages();
  if (request.measure) {
    return DecodedImage{.natural_size = natural, .animated = animated};
  }
  auto canvas = reader->TakeFirstImage();
  if (!canvas) {
    return std::unexpected(canvas.error());
  }
  return DecodedImage{
    .bitmap = ToReducedBitmap({.pixels = *std::move(canvas), .size = natural}, request),
    .natural_size = natural,
    .animated = animated};
}

}  // namespace mimikit
