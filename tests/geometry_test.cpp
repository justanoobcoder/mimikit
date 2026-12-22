#include "mimikit/geometry.hpp"

#include <doctest/doctest.h>

namespace mimikit {
namespace {

constexpr Rect kBox = {.x = 10, .y = 20, .width = 30, .height = 40};

TEST_CASE("Contains excludes the right and bottom edges") {
  CHECK(Contains(kBox, {.x = 10, .y = 20}));
  CHECK_FALSE(Contains(kBox, {.x = 40, .y = 30}));
  CHECK_FALSE(Contains(kBox, {.x = 20, .y = 60}));
}

TEST_CASE("Intersect returns the common area") {
  CHECK(Intersect(kBox, {.x = 0, .y = 0, .width = 20, .height = 30}) ==
        Rect{.x = 10, .y = 20, .width = 10, .height = 10});
}

TEST_CASE("Intersect of rectangles that only share an edge is empty") {
  CHECK(Intersect(kBox, {.x = 40, .y = 20, .width = 5, .height = 5}) == Rect{});
}

TEST_CASE("Unite covers both rectangles") {
  CHECK(Unite(kBox, {.x = 0, .y = 50, .width = 5, .height = 50}) ==
        Rect{.x = 0, .y = 20, .width = 40, .height = 80});
}

TEST_CASE("Unite ignores empty rectangles") {
  const Rect empty = {.x = 500, .y = 500, .width = 0, .height = 9};
  CHECK(Unite(kBox, empty) == kBox);
  CHECK(Unite(empty, kBox) == kBox);
  CHECK(Unite(empty, empty) == Rect{});
}

}  // namespace
}  // namespace mimikit
