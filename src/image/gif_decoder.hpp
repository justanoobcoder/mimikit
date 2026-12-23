#ifndef MIMIKIT_IMAGE_GIF_DECODER_HPP_
#define MIMIKIT_IMAGE_GIF_DECODER_HPP_

// The GIF decoder, written from the GIF89a specification. The input is untrusted.

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

#include "core/pixel_size.hpp"
#include "image/decoder.hpp"
#include "image/frame_source.hpp"
#include "mimikit/error.hpp"

namespace mimikit {

// Whether the data starts as a GIF does.
bool IsGif(std::span<const std::byte> data);

// Draws the images of a GIF one after another onto its logical screen, which starts transparent;
// the background color is ignored, as browsers do. Not thread-safe.
class GifReader final : public FrameSource {
 public:
  // Reads the header and the global color table of data that IsGif, and refuses a screen beyond the
  // limits of decoder.hpp. `data` must outlive the reader.
  static std::expected<GifReader, Error> Open(std::span<const std::byte> data);

  // The size of the logical screen.
  PixelSize size() const override { return size_; }
  // Empty before the first image.
  std::span<const uint8_t> canvas() const override { return canvas_; }
  // A pixel is either opaque or zero in all four bytes, which is premultiplied as well.
  bool premultiplied() const override { return true; }
  // From the NETSCAPE2.0 or ANIMEXTS1.0 extension, whose count n is of repetitions after the first
  // time, so that it makes n + 1 plays, as in Chromium and Firefox. Without it once.
  int plays() const override;
  // Disposes of the image before and draws the next one. Returns nullopt when no image is left: at
  // the trailer, or where the data ends or turns into something else after a whole image. Of an
  // image that is not interlaced, the data of the rows below the screen may be missing or broken.
  std::expected<std::optional<std::chrono::milliseconds>, Error> Next() override;
  void Rewind() override;

  // Whether more than one whole image is left to be read. Decompresses nothing.
  bool HasSeveralImages();
  // Draws the next image, as Next does, and returns the canvas with it, without copying it or
  // keeping anything else that the image needed. The reader must not be used again.
  std::expected<std::vector<uint8_t>, Error> TakeFirstImage();

 private:
  // RGBA; an alpha of 0 leaves the canvas as it is.
  using Palette = std::array<std::array<uint8_t, 4>, 256>;

  // What becomes of an image before the next one, as the graphic control extension says.
  enum class Disposal : uint8_t {
    kKeep,
    kClear,    // Its area becomes transparent.
    kRestore,  // Its area becomes what it was before.
  };

  // Of the image that follows.
  struct Control {
    int transparent = -1;  // The index in the palette, or -1.
    Disposal disposal = Disposal::kKeep;
    std::chrono::milliseconds duration{};
  };

  // An image descriptor.
  struct Frame {
    uint32_t left = 0;
    uint32_t top = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    bool interlaced = false;
    bool has_palette = false;  // A local color table.
  };

  // The part of an image that is on the screen.
  struct Area {
    size_t left = 0;
    size_t top = 0;
    size_t width = 0;
    size_t height = 0;
  };

  GifReader() = default;

  bool ReadByte(uint8_t& value);
  bool ReadWord(uint32_t& value);
  // Reads a color table of 2 << `bits` colors.
  bool ReadPalette(int bits, Palette& into);
  // Reads one data sub-block, empty for the terminator; nullopt if the data ends first.
  std::optional<std::span<const std::byte>> ReadSubBlock();
  // Reads data sub-blocks up to their terminator, and appends them to `into` if it is not null.
  bool ReadSubBlocks(std::vector<uint8_t>* into);
  bool ReadExtension(Control& control);
  // Reads an image after its introducer. A local color table goes into `palette`, the image data is
  // appended to `data` if that is not null.
  bool ReadImageBlocks(Frame& frame, Palette& palette, uint8_t& min_code_size,
                       std::vector<uint8_t>* data);
  std::expected<void, Error> ReadImage(const Control& control);
  Area Clip(const Frame& frame) const;
  // Does to the last image what its disposal says.
  void Dispose();
  // Copies the area of the canvas to saved_, or back.
  void Save(const Area& area);
  void Restore(const Area& area);
  // Draws indices_ onto the canvas, within drawn_.
  void Draw(const Frame& frame, const Palette& palette);

  std::span<const std::byte> data_;
  size_t first_block_ = 0;  // Where the header and the global color table end.
  size_t at_ = 0;
  PixelSize size_{};
  Palette global_{};
  bool has_global_ = false;
  std::optional<uint32_t> repetitions_;
  int frames_ = 0;  // Drawn so far in this pass.
  std::vector<uint8_t> canvas_;
  // Of the last image.
  Area drawn_{};
  Disposal disposal_ = Disposal::kKeep;
  std::vector<uint8_t> saved_;  // The area under it, only for kRestore.
  bool still_ = false;          // Only one image is drawn, so nothing is restored.
  // Kept between images, to allocate once.
  std::vector<uint8_t> compressed_;
  std::vector<uint8_t> indices_;
};

// Decodes the first image of a GIF on its logical screen, as DecodeImage says.
std::expected<DecodedImage, Error> DecodeGif(std::span<const std::byte> data,
                                             const DecodeRequest& request);

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_GIF_DECODER_HPP_
