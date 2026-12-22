#ifndef MIMIKIT_RENDERER_SHELF_PACKER_HPP_
#define MIMIKIT_RENDERER_SHELF_PACKER_HPP_

#include <cstdint>
#include <optional>
#include <vector>

namespace mimikit {

// The top left corner of an area in a square.
struct PackedPosition {
  uint32_t x = 0;
  uint32_t y = 0;

  bool operator==(const PackedPosition&) const = default;
};

// Places small rectangles, such as glyphs, in a square: in horizontal shelves, filled from left to
// right. Nothing is ever removed; a full square is replaced by a new packer. One unit stays free
// between neighbours, against bleeding.
class ShelfPacker {
 public:
  explicit ShelfPacker(uint32_t side) : side_(side) {}

  uint32_t side() const { return side_; }

  // Returns where a `width` x `height` area goes, or nothing if there is no room for it.
  std::optional<PackedPosition> Add(uint32_t width, uint32_t height);

 private:
  struct Shelf {
    uint32_t y = 0;
    uint32_t height = 0;
    uint32_t used = 0;  // Width taken, with the gaps.
  };

  uint32_t side_;
  uint32_t bottom_ = 0;  // Where the next shelf starts.
  std::vector<Shelf> shelves_;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_SHELF_PACKER_HPP_
