#ifndef MIMIKIT_IMAGE_GIF_DECODER_HPP_
#define MIMIKIT_IMAGE_GIF_DECODER_HPP_

// The GIF decoder, written from the GIF89a specification. The input is untrusted.

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

#include "core/pixel_size.hpp"
#include "image/decoder.hpp"
#include "mimikit/error.hpp"

namespace mimikit {

// Draws the images of a GIF one after another onto its logical screen, which starts transparent; the
// background color is ignored, as browsers do. Not thread-safe.
class GifReader {
 public:
  // Reads the header and the global color table, and refuses a screen beyond the limits of
  // decoder.hpp. `data` must outlive the reader.
  static std::expected<GifReader, Error> Open(std::span<const std::byte> data);

  // The size of the logical screen.
  PixelSize size() const { return size_; }
  // Straight RGBA of that size; empty before the first call of Next.
  const std::vector<uint8_t>& canvas() const { return canvas_; }

  // Draws the next image onto the canvas. Returns false when no image is left: at the trailer, or
  // where the data ends or turns into something else after a whole image. An image that is cut off
  // or broken is an error, after which the reader must not be used again.
  std::expected<bool, Error> Next();

 private:
  // RGBA; an alpha of 0 leaves the canvas as it is.
  using Palette = std::array<std::array<uint8_t, 4>, 256>;

  // Of the image that follows.
  struct Control {
    int transparent = -1;  // The index in the palette, or -1.
  };

  // An image descriptor.
  struct Frame {
    uint32_t left = 0;
    uint32_t top = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    bool interlaced = false;
  };

  GifReader() = default;

  bool ReadByte(uint8_t& value);
  bool ReadWord(uint32_t& value);
  // Reads a color table of 2 << `bits` colors.
  bool ReadPalette(int bits, Palette& into);
  // Reads data sub-blocks up to their terminator, and appends them to `into` if it is not null.
  bool ReadSubBlocks(std::vector<uint8_t>* into);
  bool ReadExtension(Control& control);
  std::expected<void, Error> ReadImage(const Control& control);
  // Draws indices_ onto the canvas, clipped to it.
  void Draw(const Frame& frame, const Palette& palette);

  std::span<const std::byte> data_;
  size_t at_ = 0;
  PixelSize size_{};
  Palette global_{};
  bool has_global_ = false;
  int frames_ = 0;  // Drawn so far.
  std::vector<uint8_t> canvas_;
  // Kept between images, to allocate once.
  std::vector<uint8_t> compressed_;
  std::vector<uint8_t> indices_;
};

// Decodes the first image of a GIF on its logical screen, as DecodeImage says.
std::expected<DecodedImage, Error> DecodeGif(std::span<const std::byte> data,
                                             const DecodeRequest& request);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_GIF_DECODER_HPP_
