#include "test_fonts.hpp"

#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <ios>
#include <span>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

namespace mimikit {
namespace {

std::string Directory() {
  const char* directory = std::getenv("MIMIKIT_TEST_FONTS");
  REQUIRE(directory != nullptr);
  return directory;
}

}  // namespace

FontconfigProvider& TestFonts() {
  // Destroyed at exit, against the usual rule for statics: fontconfig's patterns point into their
  // own memory by offsets, so LeakSanitizer takes those that a live provider keeps for leaks.
  static const std::unique_ptr<FontconfigProvider> kProvider = [] {
    auto created = FontconfigProvider::Create(
      "<fontconfig><dir>" + Directory() + "</dir><cachedir>" +
      (std::filesystem::temp_directory_path() / "mimikit-test-fontconfig").string() +
      "</cachedir>"
      "<alias><family>sans-serif</family><prefer><family>DejaVu Sans</family></prefer></alias>"
      "</fontconfig>");
    REQUIRE(created.has_value());
    return *std::move(created);
  }();
  return *kProvider;
}

std::shared_ptr<const FontFace> LoadTestFont(const std::string& file, FontFaceOptions options) {
  const std::string path = Directory() + "/" + file;
  std::ifstream stream(path, std::ios::binary);
  REQUIRE(stream.good());
  // Read in one piece: the emoji font is large, and a byte at a time is slow under sanitizers.
  auto bytes = std::make_unique<std::vector<char>>(std::filesystem::file_size(path));
  stream.read(bytes->data(), static_cast<std::streamsize>(bytes->size()));
  REQUIRE(stream.good());
  const auto data = std::as_bytes(std::span(*bytes));
  options.name = path;
  return FontFace::Create(data, [bytes = std::move(bytes)] {}, std::move(options));
}

bool IsFile(const std::shared_ptr<const FontFace>& face, std::string_view file) {
  return face && std::filesystem::path(face->options().name).filename() == file;
}

}  // namespace mimikit
