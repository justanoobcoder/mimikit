#include "platform/wayland/scale.hpp"

#include <doctest/doctest.h>

#include "scene/frame.hpp"

namespace mimikit {
namespace {

TEST_CASE("a logical size is whole pixels, at least one") {
  CHECK(ToLogicalSize({480, 320}) == LogicalSize{480, 320});
  CHECK(ToLogicalSize({100.5F, 99.4F}) == LogicalSize{101, 99});
  CHECK(ToLogicalSize({0, -3}) == LogicalSize{1, 1});
}

TEST_CASE("a pixel size rounds halves away from zero") {
  CHECK(ToPixelSize({480, 320}, 120) == PixelSize{480, 320});
  CHECK(ToPixelSize({480, 320}, 150) == PixelSize{600, 400});
  // 126.25 and 63.75.
  CHECK(ToPixelSize({101, 51}, 150) == PixelSize{126, 64});
  // 2.5 and 7.5, which rounding to even would turn into 2 and 8.
  CHECK(ToPixelSize({2, 6}, 150) == PixelSize{3, 8});
  CHECK(ToPixelSize({1, 1}, 30) == PixelSize{1, 1});
}

}  // namespace
}  // namespace mimikit
