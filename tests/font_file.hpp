#ifndef MIMIKIT_TESTS_FONT_FILE_HPP_
#define MIMIKIT_TESTS_FONT_FILE_HPP_

#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "text/font_face.hpp"

namespace mimikit {

// Reads one of the fixed fonts in $MIMIKIT_TEST_FONTS into a face.
inline std::shared_ptr<const FontFace> LoadTestFont(const std::string& file,
                                                    FontFaceOptions options = {}) {
  const char* directory = std::getenv("MIMIKIT_TEST_FONTS");
  REQUIRE(directory != nullptr);
  std::ifstream stream(std::string(directory) + "/" + file, std::ios::binary);
  REQUIRE(stream.good());
  auto bytes = std::make_unique<std::vector<char>>(std::istreambuf_iterator<char>(stream),
                                                   std::istreambuf_iterator<char>());
  const auto data = std::as_bytes(std::span(*bytes));
  options.name = file;
  return FontFace::Create(data, [bytes = std::move(bytes)] {}, std::move(options));
}

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_FONT_FILE_HPP_
