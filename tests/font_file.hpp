#ifndef MIMIKIT_TESTS_FONT_FILE_HPP_
#define MIMIKIT_TESTS_FONT_FILE_HPP_

#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <ios>
#include <memory>
#include <span>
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
  const std::string path = std::string(directory) + "/" + file;
  std::ifstream stream(path, std::ios::binary);
  REQUIRE(stream.good());
  // Read in one piece: the emoji font is large, and a byte at a time is slow under sanitizers.
  auto bytes = std::make_unique<std::vector<char>>(std::filesystem::file_size(path));
  stream.read(bytes->data(), static_cast<std::streamsize>(bytes->size()));
  REQUIRE(stream.good());
  const auto data = std::as_bytes(std::span(*bytes));
  options.name = file;
  return FontFace::Create(data, [bytes = std::move(bytes)] {}, std::move(options));
}

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_FONT_FILE_HPP_
