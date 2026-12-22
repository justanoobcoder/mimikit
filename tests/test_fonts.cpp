#include "test_fonts.hpp"

#include <cstdlib>
#include <filesystem>

namespace mimikit {

FontconfigProvider* TestFonts() {
  static const auto& provider = *new std::unique_ptr<FontconfigProvider>([] {
    const char* directory = std::getenv("MIMIKIT_TEST_FONTS");
    if (!directory) {
      return std::unique_ptr<FontconfigProvider>();
    }
    auto created = FontconfigProvider::Create(
      "<fontconfig><dir>" + std::string(directory) + "</dir><cachedir>" +
      (std::filesystem::temp_directory_path() / "mimikit-test-fontconfig").string() +
      "</cachedir>"
      "<alias><family>sans-serif</family><prefer><family>DejaVu Sans</family></prefer></alias>"
      "</fontconfig>");
    return created ? *std::move(created) : nullptr;
  }());
  return provider.get();
}

}  // namespace mimikit
