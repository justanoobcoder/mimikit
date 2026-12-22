#include "renderer/shelf_packer.hpp"

#include <cstdint>
#include <vector>

#include <doctest/doctest.h>

namespace mimikit {
namespace {

struct Area {
  PackedPosition at;
  uint32_t width;
  uint32_t height;
};

// Whether the areas are apart by at least one unit.
bool Apart(const Area& a, const Area& b) {
  return a.at.x + a.width < b.at.x || b.at.x + b.width < a.at.x || a.at.y + a.height < b.at.y ||
         b.at.y + b.height < a.at.y;
}

TEST_CASE("packed areas stay inside and keep a gap") {
  ShelfPacker packer(128);
  std::vector<Area> areas;
  // Until it is full, with mixed sizes.
  for (uint32_t i = 0; i < 1000; ++i) {
    const uint32_t width = 3 + (i * 7 % 17);
    const uint32_t height = 3 + (i * 11 % 23);
    const auto at = packer.Add(width, height);
    if (!at) {
      break;
    }
    CHECK(at->x + width <= 128);
    CHECK(at->y + height <= 128);
    for (const Area& other : areas) {
      CHECK(Apart(other, {*at, width, height}));
    }
    areas.push_back({*at, width, height});
  }
  CHECK(areas.size() > 40);
}

TEST_CASE("areas of similar height share a shelf") {
  ShelfPacker packer(4096);
  // One shelf per area would fit only seven.
  for (uint32_t height = 520; height < 532; ++height) {
    CHECK(packer.Add(500, height).has_value());
  }
}

TEST_CASE("an area as large as the square fits once") {
  ShelfPacker packer(64);
  CHECK_FALSE(packer.Add(65, 1).has_value());
  CHECK_FALSE(packer.Add(1, 65).has_value());
  CHECK(packer.Add(64, 64) == PackedPosition{0, 0});
  CHECK_FALSE(packer.Add(1, 1).has_value());
}

}  // namespace
}  // namespace mimikit
