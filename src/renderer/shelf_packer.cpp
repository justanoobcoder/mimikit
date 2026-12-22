#include "renderer/shelf_packer.hpp"

#include <algorithm>
#include <bit>

namespace mimikit {
namespace {

// Room above the first area of a shelf, so that slightly taller ones share it instead of each
// opening its own: up to an eighth of the height, and at least up to a multiple of 4.
uint32_t ShelfHeight(uint32_t height) {
  const uint32_t step = std::max(std::bit_floor(height) / 8, 4U);
  return (height + step - 1) / step * step;
}

}  // namespace

std::optional<PackedPosition> ShelfPacker::Add(uint32_t width, uint32_t height) {
  if (width > side_ || height > side_) {
    return std::nullopt;
  }
  // The lowest shelf that fits wastes the least.
  Shelf* best = nullptr;
  for (Shelf& shelf : shelves_) {
    if (shelf.height >= height && shelf.used + width <= side_ &&
        (best == nullptr || shelf.height < best->height)) {
      best = &shelf;
    }
  }
  // A much taller shelf is kept for larger areas while there is room for a new one.
  const bool room_below = bottom_ + height <= side_;
  if (best == nullptr || (room_below && best->height > height + (height / 2))) {
    if (!room_below) {
      return std::nullopt;
    }
    const uint32_t tall = std::min(ShelfHeight(height), side_ - bottom_);
    best = &shelves_.emplace_back(Shelf{.y = bottom_, .height = tall});
    bottom_ += tall + 1;
  }
  const PackedPosition position{best->used, best->y};
  best->used += width + 1;
  return position;
}

}  // namespace mimikit
