#include "text/font_face.hpp"

#include <array>
#include <cstddef>

#include <doctest/doctest.h>

namespace mimikit {
namespace {

TEST_CASE("a font face releases its data with the last reference") {
  const std::array<std::byte, 4> data{};
  int released = 0;
  auto face = FontFace::Create(data, [&released] { ++released; }, {.collection_index = 2});
  CHECK(face->data().data() == data.data());
  CHECK(face->options().collection_index == 2);
  auto copy = face;
  face.reset();
  CHECK(released == 0);
  copy.reset();
  CHECK(released == 1);
}

TEST_CASE("font faces of the same data have different ids") {
  const std::array<std::byte, 4> data{};
  CHECK(FontFace::Create(data, {}, {})->id() != FontFace::Create(data, {}, {})->id());
}

}  // namespace
}  // namespace mimikit
